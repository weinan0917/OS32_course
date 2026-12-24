#include "kernel.h"

#define TIME_SLICE 5u  // 每个时间片5个时钟周期，约50ms

struct process processes[PROC_MAX], *current;  // 进程表和当前进程
u32 ticks;
static u8 stacks[PROC_MAX][KSTACK_SIZE] __attribute__((aligned(16)));  // 进程表下标和内核栈下标一一对应
static struct process *ready_head, *ready_tail;  // 就绪队列队首和队尾
static u32 next_pid = 1;  // 从1开始分配进程号，0号留给idle
static u32 slice;  // 当前时间片已用的时钟数
static u64 wait_order;  // 记录各进程阻塞的先后次序

// 取进程p的内核栈顶，栈从高地址向低地址增长
static u32 kernel_stack_top(struct process *p)
{
    return (u32)(stacks[p - processes] + KSTACK_SIZE);
}

// 就绪队列为空时运行idle，执行hlt等待中断
static void idle(void)
{
    for (;;)
        __asm__ volatile ("hlt");
}

// 在内核栈顶构造首次运行的中断栈帧，iretd后从entry开始执行
static struct trap *build_first_frame(struct process *p, u32 entry, u32 esp, int user)
{
    struct trap *frame = (void *)(kernel_stack_top(p) - sizeof(struct trap));
    memset(frame, 0, sizeof(*frame));
    frame->cs = user ? 0x1b : 0x08;  // 按运行特权级选择用户代码段或内核代码段
    frame->ss = user ? 0x23 : 0x10;
    frame->ds = frame->es = frame->fs = frame->gs = frame->ss;
    frame->eip = entry;
    frame->esp = esp;
    frame->eflags = 0x202;  // IF置1，允许响应外部中断
    p->frame = frame;
    return frame;
}

// 创建0号进程，使用内核页目录，工作目录为根目录
void proc_init(void)
{
    current = &processes[0];
    current->pid = 0;
    current->parent = -1;
    current->state = P_RUNNING;
    current->cwd = 1;
    current->directory = vm_kernel_directory();
    memcpy(current->name, "idle", 5);
    build_first_frame(current, (u32)idle, 0, 0);
}

// 将进程p置为就绪态，插入就绪队列队尾
void proc_ready(struct process *p)
{
    p->state = P_READY;
    p->reason = W_NONE;
    p->next = 0;
    if (ready_tail)
        ready_tail->next = p;
    else
        ready_head = p;  // 原队列为空，p同时为队首和队尾
    ready_tail = p;
}

// 将已就绪的进程p移出单链表
static void ready_unlink(struct process *p)
{
    struct process *previous = 0;
    for (struct process *q = ready_head; q != p; q = q->next)
        previous = q;
    if (previous)
        previous->next = p->next;
    else
        ready_head = p->next;
    // 删除队尾时更新尾指针，若只有一个结点，队首和队尾均为空
    if (ready_tail == p)
        ready_tail = previous;
    p->next = 0;
}

// 按进程号查找PCB，表项可重复使用，表下标不等于进程号
struct process *proc_find(i32 pid)
{
    for (u32 i = 0; i < PROC_MAX; ++i)
        if (processes[i].state != P_FREE && processes[i].pid == pid)
            return &processes[i];
    return 0;
}

// 创建子进程，path指定可执行文件，arg为参数串，成功返回子进程号，失败返回ERR
int proc_spawn(struct process *parent, const char *path, const char *arg)
{
    u32 id = fs_lookup(parent->cwd, path);
    struct file_info file;
    struct exec_header header;
    // 先读OEX1文件头，程序代码在首次访问时调入
    if (fs_stat(id, &file) < 0 ||
        fs_read(id, 0, &header, sizeof(header)) != sizeof(header))
        return ERR;
    // 检查映像长度和入口范围，代码和只读数据按整页设置只读权限
    if (header.magic != EXEC_MAGIC || header.file_size != file.size - sizeof(header) ||
        header.text_size % PAGE || header.text_size > header.file_size ||
        header.file_size > header.mem_size || header.mem_size > HEAP_LIMIT ||
        header.entry < USER_BASE || header.entry - USER_BASE >= header.text_size)
        return ERR;
    struct process *p = 0;
    // 从1号表项开始查找空闲PCB，已退出但未回收的表项不能使用
    for (u32 i = 1; i < PROC_MAX; ++i) {
        if (processes[i].state == P_FREE) {
            p = &processes[i];
            break;
        }
    }
    if (!p)
        return ERR;
    memset(p, 0, sizeof(*p));
    p->directory = vm_create();
    if (!p->directory)
        return ERR;
    p->pid = next_pid;
    p->parent = parent->pid;
    p->cwd = parent->cwd;  // 继承父进程工作目录
    p->executable = id;  // 保留可执行文件的i节点号，缺页时按此读盘
    p->image_bytes = header.file_size;
    p->image_end = (USER_BASE + header.mem_size + PAGE - 1) & ~(PAGE - 1);  // 将映像结束地址向上取整到页边界
    p->heap_end = p->image_end;  // 初始堆长度为0
    p->text_end = USER_BASE + header.text_size;
    memcpy(p->name, file.name, sizeof(p->name));
    // 将参数串放到用户栈高端，再将字符串的用户地址压入栈顶
    u32 length = strlen(arg) + 1;
    u32 string = USER_TOP - length;
    u32 esp = (string & ~15u) - sizeof(u32);  // 向下按16字节对齐，再留4字节存参数指针
    if (vm_copy_to(p, string, arg, length) < 0 ||
        vm_copy_to(p, esp, &string, sizeof(string)) < 0) {
        vm_destroy(p);  // 拷贝失败，归还已分配的页框和页表
        return ERR;
    }
    build_first_frame(p, header.entry, esp, 1);
    ++next_pid;
    proc_ready(p);  // 栈和页目录准备好后才入就绪队列
    return p->pid;
}

// 阻塞进程p，记录阻塞原因和等待对象
void proc_stop(struct process *p, u32 reason, u32 value)
{
    // 已入队的进程先出队，当前进程在中断返回前再调度
    if (p->state == P_READY)
        ready_unlink(p);
    p->state = P_BLOCKED;
    p->reason = reason;
    p->wait_value = value;
    p->wait_order = ++wait_order;
}

// 阻塞当前进程
void proc_block(u32 reason, u32 value)
{
    proc_stop(current, reason, value);
}

// 处理一次时钟中断，唤醒睡眠到期的进程，时间片用完返回1
int proc_clock(void)
{
    ++ticks;
    vm_sample();  // 采样页表访问位
    for (u32 i = 1; i < PROC_MAX; ++i) {
        struct process *p = &processes[i];
        // 先做无符号减法再转为有符号数，时钟计数回绕后仍能判断是否到期
        if (p->state == P_BLOCKED && p->reason == W_SLEEP && (i32)(ticks - p->deadline) >= 0)
            proc_ready(p);
    }
    if (++slice == TIME_SLICE) {
        slice = 0;
        return 1;
    }
    return 0;
}

// 父进程等待p或任一子进程退出时，将父进程唤醒
static void notify_parent(struct process *p)
{
    struct process *parent = proc_find(p->parent);
    if (parent && parent->state == P_BLOCKED && parent->reason == W_CHILD &&
        (parent->wait_value == (u32)p->pid || parent->wait_value == (u32)WAIT_ANY))
        proc_ready(parent);
}

// 终止进程p，释放所占资源，保留退出码供父进程读取
void proc_exit(struct process *p, i32 status)
{
    if (p->state == P_READY)
        ready_unlink(p);
    p->state = P_ZOMBIE;
    p->reason = W_NONE;
    p->status = status & 255;  // 保留退出码低8位
    sync_exit(p);
    struct process *init = proc_find(1);
    i32 adopter = init && init->state != P_ZOMBIE ? 1 : 0;  // 孤儿进程交给init，init已退出时交给0号进程
    for (u32 i = 1; i < PROC_MAX; ++i) {
        struct process *child = &processes[i];
        if (child->state == P_FREE || child->parent != p->pid)
            continue;
        child->parent = adopter;
        // 子进程若已退出，需再通知新的父进程
        if (child->state == P_ZOMBIE)
            notify_parent(child);
    }
    notify_parent(p);
    // 当前进程的页目录仍由CR3使用，切换后再回收，其他进程可直接回收
    if (p != current)
        vm_destroy(p);
}

// 等待指定子进程退出，pid为WAIT_ANY时等待任一子进程
int proc_wait(i32 pid, u32 result)
{
    struct process *zombie = 0;
    int children = 0;
    for (u32 i = 1; i < PROC_MAX; ++i) {
        struct process *p = &processes[i];
        if (p->state == P_FREE || p->parent != current->pid ||
            (pid != WAIT_ANY && p->pid != pid))
            continue;
        children = 1;
        if (p->state == P_ZOMBIE) {
            zombie = p;
            break;
        }
    }
    // 没有符合条件的子进程时返回ERR
    if (!children)
        return ERR;
    // 有子进程但还未退出，阻塞父进程，唤醒后由u_wait重试
    if (!zombie) {
        proc_block(W_CHILD, pid);
        return AGAIN;
    }
    struct wait_info event = { zombie->pid, zombie->status };
    if (vm_copy_to(current, result, &event, sizeof(event)) < 0)
        return ERR;
    zombie->state = P_FREE;  // 成功写回子进程号和退出码后才释放PCB
    return 0;
}

// 按时间片轮转法调度，返回选中进程的中断栈帧地址
struct trap *proc_schedule(int rotate)
{
    struct process *old = current;
    if (old->state == P_RUNNING) {
        // 队列为空或普通进程无需轮转时，继续运行当前进程
        if (!ready_head || (old->pid && !rotate))
            return old->frame;
        // 普通进程排到队尾，idle不入队，阻塞或退出的进程也不入队
        if (old->pid)
            proc_ready(old);
        else
            old->state = P_READY;
    }
    if (ready_head) {
        current = ready_head;  // 取就绪队首进程
        ready_head = current->next;
        if (!ready_head)
            ready_tail = 0;
        current->next = 0;
    } else {
        current = &processes[0];  // 无就绪进程，选择idle
    }
    current->state = P_RUNNING;
    slice = 0;
    arch_switch(current->directory, kernel_stack_top(current));  // 更新TSS中的ESP0并切换CR3
    // 原进程退出后，切换到新页目录才能销毁原地址空间
    if (old->state == P_ZOMBIE)
        vm_destroy(old);
    // 0号进程不调用wait，由调度器回收其已退出的子进程
    for (u32 i = 1; i < PROC_MAX; ++i)
        if (processes[i].state == P_ZOMBIE && processes[i].parent == 0)
            processes[i].state = P_FREE;
    return current->frame;
}

// 首次调度，直接恢复选中进程的现场
void proc_start(void)
{
    trap_resume(proc_schedule(1));
}
