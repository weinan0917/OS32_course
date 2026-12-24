#include "kernel.h"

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

static int process_info(u32 slot, u32 dest)
{
    if (slot >= PROC_MAX || processes[slot].state == P_FREE)
        return ERR;
    struct process *p = &processes[slot];
    struct proc_info info = { .pid = p->pid, .parent = p->parent, .state = p->state, .reason = p->reason };
    info.resident_pages = p->resident_count;
    info.resident_limit = p->resident_limit;
    info.refaults = p->refaults;
    memcpy(info.name, p->name, sizeof(info.name));
    return vm_copy_to(current, dest, &info, sizeof(info));
}

static int process_control(u32 call, i32 pid)
{
    struct process *p = proc_find(pid);
    if (pid <= 1 || !p || p->state == P_ZOMBIE)
        return ERR;
    if (call == SYS_KILL) {
        proc_exit(p, 137);
    } else if (call == SYS_STOP) {
        if (p->state != P_READY && p->state != P_RUNNING)
            return BUSY;
        proc_stop(p, W_PARK, 0);
    } else {
        if (p->state != P_BLOCKED || p->reason != W_PARK)
            return BUSY;
        proc_ready(p);
    }
    return 0;
}

static int file_io(u32 call, u32 id, u32 offset, u32 addr, u32 length)
{
    u8 buffer[SECTOR_SIZE];
    if (call == SYS_FS_WRITE && (offset > FS_FILE_MAX || length > FS_FILE_MAX - offset))
        return ERR;
    if (!length)
        return call == SYS_FS_WRITE ? fs_write(id, offset, buffer, 0)
                                    : fs_read(id, offset, buffer, 0);
    u32 done = 0;
    while (done < length) {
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
        if (n < 0)
            return done ? (int)done : n;
        done += n;
        if ((u32)n < part)
            break;
    }
    return done;
}

static int fs_call(u32 call, u32 pathname, u32 b, u32 c, u32 d)
{
    char path[PATH_MAX];
    if (call == SYS_PWD) {
        if (fs_path(current->cwd, path) < 0 || b <= strlen(path))
            return ERR;
        return vm_copy_to(current, pathname, path, strlen(path) + 1);
    }
    if (vm_string(current, path, pathname, sizeof(path)) < 0)
        return ERR;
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
        u32 cursor = b;
        int result = fs_list(id, &cursor, &info);
        if (result <= 0)
            return result;
        if (vm_copy_to(current, c, &info, sizeof(info)) < 0 ||
            vm_copy_to(current, d, &cursor, sizeof(cursor)) < 0)
            return ERR;
        return 1;
    }
    if (fs_stat(id, &info) < 0)
        return ERR;
    if (call == SYS_CD) {
        if (info.type != FS_DIR)
            return ERR;
        current->cwd = id;
        return 0;
    }
    return vm_copy_to(current, b, &info, sizeof(info));
}

static int invoke(u32 call, u32 a, u32 b, u32 c, u32 d)
{
    switch (call) {
    case SYS_EXIT:
        proc_exit(current, a);
        return 0;
    case SYS_WRITE:
        return console_output(a, b);
    case SYS_GETCH: {
        int ch = keyboard_get();
        if (ch == AGAIN)
            proc_block(W_KEY, 0);
        return ch;
    }
    case SYS_SPAWN: {
        char path[PATH_MAX], arg[ARG_MAX];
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
        u32 amount[3];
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

int syscall(struct trap *frame)
{
    u32 call = frame->eax;
    frame->eax = invoke(call, frame->ebx, frame->ecx, frame->edx, frame->esi);
    return call == SYS_YIELD;
}
