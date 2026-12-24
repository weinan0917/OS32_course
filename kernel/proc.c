#include "kernel.h"

struct process processes[PROC_MAX], *current;
u32 ticks;
static u8 stacks[PROC_MAX][KSTACK_SIZE] __attribute__((aligned(16)));
static struct process *ready_head, *ready_tail;
static u32 next_pid = 1;
static u32 slice;
static u64 wait_order;

static u32 stack_top(struct process *p)
{
    return (u32)(stacks[p - processes] + KSTACK_SIZE);
}

static void idle(void)
{
    for (;;)
        __asm__ volatile ("hlt");
}

static struct trap *new_frame(struct process *p, u32 entry, u32 esp, int user)
{
    struct trap *frame = (void *)(stack_top(p) - sizeof(struct trap));
    memset(frame, 0, sizeof(*frame));
    frame->cs = user ? 0x1b : 0x08;
    frame->ss = user ? 0x23 : 0x10;
    frame->ds = frame->es = frame->fs = frame->gs = frame->ss;
    frame->eip = entry;
    frame->esp = esp;
    frame->eflags = 0x202;
    p->frame = frame;
    return frame;
}

void proc_init(void)
{
    current = &processes[0];
    current->pid = 0;
    current->parent = -1;
    current->state = P_RUNNING;
    current->cwd = 1;
    current->directory = vm_kernel_directory();
    memcpy(current->name, "idle", 5);
    new_frame(current, (u32)idle, 0, 0);
}

void proc_ready(struct process *p)
{
    p->state = P_READY;
    p->reason = W_NONE;
    p->next = 0;
    if (ready_tail)
        ready_tail->next = p;
    else
        ready_head = p;
    ready_tail = p;
}

static void remove_ready(struct process *p)
{
    struct process *previous = 0;
    for (struct process *q = ready_head; q != p; q = q->next)
        previous = q;
    if (previous)
        previous->next = p->next;
    else
        ready_head = p->next;
    if (ready_tail == p)
        ready_tail = previous;
    p->next = 0;
}

struct process *proc_find(i32 pid)
{
    for (u32 i = 0; i < PROC_MAX; ++i)
        if (processes[i].state != P_FREE && processes[i].pid == pid)
            return &processes[i];
    return 0;
}

int proc_spawn(struct process *parent, const char *path, const char *arg)
{
    u32 id = fs_lookup(parent->cwd, path);
    struct file_info file;
    struct exec_header header;
    if (fs_stat(id, &file) < 0 || file.type != FS_FILE ||
        fs_read(id, 0, &header, sizeof(header)) != sizeof(header))
        return ERR;
    if (header.magic != EXEC_MAGIC || header.file_size != file.size - sizeof(header) ||
        !header.text_size || header.text_size % PAGE || header.text_size > header.file_size ||
        header.file_size > header.mem_size || header.mem_size > HEAP_LIMIT ||
        header.entry < USER_BASE || header.entry - USER_BASE >= header.text_size)
        return ERR;
    struct process *p = 0;
    for (u32 i = 1; i < PROC_MAX; ++i) {
        if (processes[i].state == P_FREE) {
            p = &processes[i];
            break;
        }
    }
    if (!p || next_pid > 0x7fffffff)
        return ERR;
    memset(p, 0, sizeof(*p));
    p->directory = vm_create(p);
    if (!p->directory)
        return ERR;
    p->pid = next_pid;
    p->parent = parent->pid;
    p->cwd = parent->cwd;
    p->executable = id;
    p->image_bytes = header.file_size;
    p->image_end = (USER_BASE + header.mem_size + PAGE - 1) & ~(PAGE - 1);
    p->heap_end = p->image_end;
    p->text_end = USER_BASE + header.text_size;
    memcpy(p->name, file.name, sizeof(p->name));
    u32 length = strlen(arg) + 1;
    u32 string = USER_TOP - length;
    u32 esp = (string & ~15u) - sizeof(u32);
    if (vm_copy_to(p, string, arg, length) < 0 ||
        vm_copy_to(p, esp, &string, sizeof(string)) < 0) {
        vm_destroy(p);
        return ERR;
    }
    new_frame(p, header.entry, esp, 1);
    ++next_pid;
    proc_ready(p);
    return p->pid;
}

void proc_stop(struct process *p, u32 reason, u32 value)
{
    if (p->state == P_READY)
        remove_ready(p);
    p->state = P_BLOCKED;
    p->reason = reason;
    p->wait_value = value;
    p->wait_order = ++wait_order;
}

void proc_block(u32 reason, u32 value)
{
    proc_stop(current, reason, value);
}

void proc_wake(u32 reason, u32 value)
{
    for (u32 i = 1; i < PROC_MAX; ++i) {
        struct process *p = &processes[i];
        if (p->state == P_BLOCKED && p->reason == (i32)reason && p->wait_value == value)
            proc_ready(p);
    }
}

int proc_clock(void)
{
    ++ticks;
    vm_sample();
    for (u32 i = 1; i < PROC_MAX; ++i) {
        struct process *p = &processes[i];
        if (p->state == P_BLOCKED && p->reason == W_SLEEP && (i32)(ticks - p->deadline) >= 0)
            proc_ready(p);
    }
    if (++slice == 5) {
        slice = 0;
        return 1;
    }
    return 0;
}

static void notify_parent(struct process *p)
{
    struct process *parent = proc_find(p->parent);
    if (parent && parent->state == P_BLOCKED && parent->reason == W_CHILD &&
        (parent->wait_value == (u32)p->pid || parent->wait_value == (u32)WAIT_ANY))
        proc_ready(parent);
}

void proc_exit(struct process *p, i32 status)
{
    if (p->state == P_READY)
        remove_ready(p);
    p->state = P_ZOMBIE;
    p->reason = W_NONE;
    p->status = status & 255;
    sync_exit(p);
    struct process *init = proc_find(1);
    i32 adopter = init && init->state != P_ZOMBIE ? 1 : 0;
    for (u32 i = 1; i < PROC_MAX; ++i) {
        struct process *child = &processes[i];
        if (child->state == P_FREE || child->parent != p->pid)
            continue;
        child->parent = adopter;
        if (child->state == P_ZOMBIE)
            notify_parent(child);
    }
    notify_parent(p);
    if (p != current)
        vm_destroy(p);
}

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
    if (!children)
        return ERR;
    if (!zombie) {
        proc_block(W_CHILD, pid);
        return AGAIN;
    }
    struct wait_info event = { zombie->pid, zombie->status };
    if (vm_copy_to(current, result, &event, sizeof(event)) < 0)
        return ERR;
    zombie->state = P_FREE;
    return 0;
}

struct trap *proc_schedule(int rotate)
{
    struct process *old = current;
    if (old->state == P_RUNNING) {
        if (!ready_head || (old->pid && !rotate))
            return old->frame;
        if (old->pid)
            proc_ready(old);
        else
            old->state = P_READY;
    }
    if (ready_head) {
        current = ready_head;
        ready_head = current->next;
        if (!ready_head)
            ready_tail = 0;
        current->next = 0;
    } else {
        current = &processes[0];
    }
    current->state = P_RUNNING;
    slice = 0;
    arch_switch(current->directory, stack_top(current));
    /* The old page directory can be freed once CR3 stops referencing it. */
    if (old->state == P_ZOMBIE)
        vm_destroy(old);
    for (u32 i = 1; i < PROC_MAX; ++i)
        if (processes[i].state == P_ZOMBIE && processes[i].parent == 0)
            processes[i].state = P_FREE;
    return current->frame;
}

void proc_start(void)
{
    trap_resume(proc_schedule(1));
}
