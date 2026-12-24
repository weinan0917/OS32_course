#include "kernel.h"

// 将用户区[src, src+count)的内容分批写到终端，返回实际写入字节数
static int console_output(u32 src, u32 count)
{
    char buffer[128];
    u32 done = 0;
    while (done < count) {
        u32 part = count - done;
        if (part > sizeof(buffer))
            part = sizeof(buffer);
        if (vm_copy_from(current, buffer, src + done, part) < 0)
            return done ? (int)done : ERR;
        for (u32 i = 0; i < part; ++i)
            console_put(buffer[i]);
        done += part;
    }
    return done;
}

// 取进程表中下标为slot的进程信息，拷贝到用户地址dest
static int process_info(u32 slot, u32 dest)
{
    if (slot >= PROC_MAX || processes[slot].state == P_FREE)
        return ERR;
    struct process *p = &processes[slot];
    struct proc_info info = { .pid = p->pid, .parent = p->parent, .state = p->state, .reason = p->reason };
    info.resident_pages = p->resident_count;
    memcpy(info.name, p->name, sizeof(info.name));
    return vm_copy_to(current, dest, &info, sizeof(info));
}

// 终止、挂起或唤醒指定进程
static int process_control(u32 call, i32 pid)
{
    struct process *p = proc_find(pid);
    // 不操作0号、1号和已退出的进程
    if (pid <= 1 || !p || p->state == P_ZOMBIE)
        return ERR;
    if (call == SYS_KILL) {
        proc_exit(p, 137);  // 强制终止时退出码为137
    } else if (call == SYS_STOP) {
        if (p->state != P_READY && p->state != P_RUNNING)
            return BUSY;
        proc_stop(p, W_PARK, 0);
    } else {
        // 只唤醒由stop或park挂起的进程，不能跳过其他等待条件
        if (p->state != P_BLOCKED || p->reason != W_PARK)
            return BUSY;
        proc_ready(p);
    }
    return 0;
}

// 从文件偏移offset开始读写length个字节，addr为用户缓冲区首地址
static int file_io(u32 call, u32 id, u32 offset, u32 addr, u32 length)
{
    u8 buffer[SECTOR_SIZE];  // 每次最多中转一个扇区，跨页拷贝由vm_copy处理
    if (call == SYS_FS_WRITE && (offset > FS_FILE_MAX || length > FS_FILE_MAX - offset))
        return ERR;
    u32 done = 0;
    do {
        u32 part = length - done;
        if (part > sizeof(buffer))
            part = sizeof(buffer);
        int n;
        if (call == SYS_FS_WRITE) {
            if (vm_copy_from(current, buffer, addr + done, part) < 0)
                return done ? (int)done : ERR;
            n = fs_write(id, offset + done, buffer, part);
        } else {
            n = fs_read(id, offset + done, buffer, part);
            if (n > 0 && vm_copy_to(current, addr + done, buffer, n) < 0)
                return done ? (int)done : ERR;
        }
        // 中途失败时返回已完成字节数，尚未传送数据时返回错误码
        if (n < 0)
            return done ? (int)done : n;
        done += n;
        // 读到文件末尾或只写入部分数据时停止
        if ((u32)n < part)
            break;
    } while (done < length);
    return done;
}

// 处理文件和目录的系统调用，路径相对当前进程的工作目录解析
static int fs_call(u32 call, u32 pathname, u32 b, u32 c, u32 d)
{
    char path[PATH_MAX];
    // pwd的第一个参数为输出缓冲区，长度要包含结束符
    if (call == SYS_PWD) {
        if (fs_path(current->cwd, path) < 0 || b <= strlen(path))
            return ERR;
        return vm_copy_to(current, pathname, path, strlen(path) + 1);
    }
    if (vm_string(current, path, pathname, sizeof(path)) < 0)
        return ERR;
    // 创建文件时只要求父目录存在，最后一级由fs_create处理
    if (call == SYS_FS_CREATE)
        return fs_create(current->cwd, path, b);
    u32 id = fs_lookup(current->cwd, path);
    if (!id)
        return ERR;
    if (call == SYS_FS_REMOVE)
        return fs_remove(id);
    if (call == SYS_FS_READ || call == SYS_FS_WRITE)
        return file_io(call, id, b, c, d);
    struct file_info info;
    if (call == SYS_FS_LIST) {
        u32 cursor = b;  // b为本次查找起点，c和d分别接收目录项和下次查找位置
        int result = fs_list(id, &cursor, &info);
        if (result <= 0)
            return result;
        if (vm_copy_to(current, c, &info, sizeof(info)) < 0 ||
            vm_copy_to(current, d, &cursor, sizeof(cursor)) < 0)
            return ERR;
        return 1;
    }
    fs_stat(id, &info);
    if (call == SYS_CD) {
        if (info.type != FS_DIR)
            return ERR;
        current->cwd = id;  // 当前工作目录保存的是i节点号
        return 0;
    }
    return vm_copy_to(current, b, &info, sizeof(info));
}

// 按系统调用号call分派，a、b、c、d为用户传入的4个参数
static int dispatch_call(u32 call, u32 a, u32 b, u32 c, u32 d)
{
    switch (call) {
    case SYS_EXIT:
        proc_exit(current, a);
        return 0;
    case SYS_WRITE:
        return console_output(a, b);
    case SYS_SPAWN: {
        char path[PATH_MAX], arg[ARG_MAX];
        // 先从父进程取程序路径和参数串，再为子进程建立地址空间
        if (vm_string(current, path, a, sizeof(path)) < 0 ||
            vm_string(current, arg, b, sizeof(arg)) < 0)
            return ERR;
        return proc_spawn(current, path, arg);
    }
    case SYS_WAIT:
        return proc_wait(a, b);
    case SYS_YIELD:
        return 0;
    case SYS_SLEEP:
        // 限制睡眠时长不超过时钟计数范围的一半，供proc_clock判断到期
        if (a > 0x7fffffff)
            return ERR;
        if (a) {
            current->deadline = ticks + a;
            proc_block(W_SLEEP, 0);
        }
        return 0;
    case SYS_PID:
        return current->pid;
    case SYS_PS:
        return process_info(a, b);
    case SYS_KILL: case SYS_STOP: case SYS_WAKE:
        return process_control(call, a);
    case SYS_PARK:
        proc_block(W_PARK, 0);
        return 0;
    case SYS_TICKS:
        return ticks;
    // 扩展堆区，返回原堆顶，首次访问新增地址时再分配物理页
    case SYS_GROW: {
        u32 base = current->heap_end;
        if (a > HEAP_LIMIT - (base - current->image_end))
            return 0;
        current->heap_end += a;
        return base;
    }
    case SYS_FS_STAT: case SYS_FS_READ: case SYS_FS_WRITE: case SYS_FS_CREATE:
    case SYS_FS_REMOVE: case SYS_FS_LIST: case SYS_CD: case SYS_PWD:
        return fs_call(call, a, b, c, d);
    case SYS_SYNC_NEW:
        return sync_new(a, b);
    case SYS_SYNC_WAIT:
        return sync_wait(a);
    case SYS_SYNC_POST:
        return sync_post(a);
    case SYS_SYNC_CLOSE:
        return sync_close(a);
    case SYS_SHARE_NEW:
        return share_new(a);
    case SYS_SHARE_GET: {
        i32 value;
        if (share_get(a, &value) < 0)
            return ERR;
        return vm_copy_to(current, b, &value, sizeof(value));
    }
    case SYS_SHARE_SET:
        return share_set(a, b);
    case SYS_SHARE_CLOSE:
        return share_close(a);
    case SYS_CLAIM: case SYS_REQUEST: case SYS_RELEASE: {
        u32 amount[3];  // 按资源类别依次存放声明量、请求量或归还量
        if (vm_copy_from(current, amount, a, sizeof(amount)) < 0)
            return ERR;
        if (call == SYS_CLAIM)
            return banker_claim(amount);
        if (call == SYS_REQUEST)
            return banker_request(amount);
        return banker_release(amount);
    }
    default:
        return ERR;
    }
}

// 从中断栈帧取系统调用号和参数，结果写回保存的EAX
int syscall(struct trap *frame)
{
    u32 call = frame->eax;
    frame->eax = dispatch_call(call, frame->ebx, frame->ecx, frame->edx, frame->esi);
    return call == SYS_YIELD;  // 返回给调度器，主动让出CPU时请求轮转
}
