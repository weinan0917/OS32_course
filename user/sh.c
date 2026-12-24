#include "os.h"

static void readline(char *line, u32 capacity)
{
    u32 used = 0;
    for (;;) {
        char c = u_getch();
        if (c == '\n') {
            u_puts("\n");
            line[used] = 0;
            return;
        }
        if (c == '\b') {
            if (used) {
                --used;
                u_puts("\b");
            }
        } else if (c >= ' ' && c <= '~' && used + 1 < capacity) {
            line[used++] = c;
            u_write(&c, 1);
        }
    }
}

static char *word(char **rest)
{
    char *p = *rest;
    while (*p == ' ')
        ++p;
    char *start = p;
    while (*p && *p != ' ')
        ++p;
    if (*p)
        *p++ = 0;
    while (*p == ' ')
        ++p;
    *rest = p;
    return start;
}

static void ps(void)
{
    static const char *const states[] = {"free", "ready", "run", "block", "zombie"};
    static const char *const reasons[] = {"-", "sleep", "child", "key", "sync", "park"};
    u_puts("PID PPID STATE WAIT PAGES/LIMIT REFAULTS NAME\n");
    for (u32 slot = 0; slot < PROC_MAX; ++slot) {
        struct proc_info p;
        if (u_ps(slot, &p) < 0)
            continue;
        u_number(p.pid);
        u_puts(" ");
        u_number(p.parent);
        u_puts(" ");
        u_puts(states[p.state]);
        u_puts(" ");
        u_puts(reasons[p.reason]);
        u_puts(" ");
        u_number(p.resident_pages);
        u_puts("/");
        u_number(p.resident_limit);
        u_puts(" ");
        u_number(p.refaults);
        u_puts(" ");
        u_puts(p.name);
        u_puts("\n");
    }
}

static int list(const char *path)
{
    struct file_info info;
    u32 cursor = 0;
    int result;
    while ((result = u_list(path, &cursor, &info)) > 0) {
        u_puts(info.name);
        if (info.type == FS_DIR)
            u_puts("/");
        else {
            u_puts(" ");
            u_number(info.size);
        }
        u_puts("\n");
    }
    return result;
}

static int cat(const char *path)
{
    char data[128];
    u32 offset = 0;
    struct file_info info;
    if (u_stat(path, &info) < 0 || info.type != FS_FILE)
        return ERR;
    while (offset < info.size) {
        u32 size = info.size - offset;
        if (size > sizeof(data))
            size = sizeof(data);
        int n = u_read(path, offset, data, size);
        if (n <= 0)
            return ERR;
        u_write(data, n);
        offset += n;
    }
    u_puts("\n");
    return 0;
}

static int append(const char *path, const char *text)
{
    struct file_info info;
    if (u_stat(path, &info) < 0) {
        if (u_create(path, FS_FILE) < 0 || u_stat(path, &info) < 0)
            return ERR;
    }
    if (info.type != FS_FILE)
        return ERR;
    u32 n = u_len(text);
    return u_writefile(path, info.size, text, n) == (int)n ? 0 : ERR;
}

static int launch(const char *name, char *arg)
{
    u32 length = u_len(arg);
    while (length && arg[length - 1] == ' ')
        arg[--length] = 0;
    int background = length && arg[length - 1] == '&';
    if (background) {
        arg[--length] = 0;
        while (length && arg[length - 1] == ' ')
            arg[--length] = 0;
    }
    char path[PATH_MAX];
    const char *target = name;
    const char *p = name;
    while (*p && *p != '/')
        ++p;
    if (!*p) {
        u32 n = u_len(name);
        if (n > NAME_MAX)
            return ERR;
        path[0] = '/'; path[1] = 'b'; path[2] = 'i'; path[3] = 'n'; path[4] = '/';
        for (u32 i = 0; i <= n; ++i)
            path[5 + i] = name[i];
        target = path;
    }
    int pid = u_spawn(target, arg);
    if (pid < 0)
        return ERR;
    if (background) {
        u_puts("pid ");
        u_number(pid);
    } else {
        int status = u_join(pid);
        u_puts("exit ");
        u_number(status);
    }
    u_puts("\n");
    return 0;
}

static int command(const char *cmd, char *arg)
{
    if (u_equal(cmd, "help"))
        u_puts("ps | stop PID | wake PID | kill PID | wait PID\n"
               "pwd | cd DIR | ls [DIR] | mkdir DIR | touch FILE | rm PATH\n"
               "cat FILE | append FILE TEXT | run PROGRAM [ARG] [&] | exit\n"
               "Programs: proctest, syncdemo, deadlock, vmtest\n");
    else if (u_equal(cmd, "ps"))
        ps();
    else if (u_equal(cmd, "pwd")) {
        char path[PATH_MAX];
        if (u_pwd(path, sizeof(path)) < 0)
            return ERR;
        u_puts(path);
        u_puts("\n");
    } else if (u_equal(cmd, "ls")) {
        return list(*arg ? arg : ".");
    } else if (u_equal(cmd, "cd")) {
        return u_cd(*arg ? arg : "/");
    } else if (u_equal(cmd, "mkdir") || u_equal(cmd, "touch")) {
        return u_create(arg, u_equal(cmd, "mkdir") ? FS_DIR : FS_FILE);
    } else if (u_equal(cmd, "rm")) {
        return u_remove(arg);
    } else if (u_equal(cmd, "cat")) {
        return cat(arg);
    } else if (u_equal(cmd, "append")) {
        const char *path = word(&arg);
        return append(path, arg);
    } else if (u_equal(cmd, "stop") || u_equal(cmd, "wake") ||
               u_equal(cmd, "kill") || u_equal(cmd, "wait")) {
        u32 pid;
        if (u_unpack(arg, &pid, 1) < 0)
            return ERR;
        if (u_equal(cmd, "stop"))
            return u_stop(pid);
        if (u_equal(cmd, "wake"))
            return u_wake(pid);
        if (u_equal(cmd, "kill"))
            return u_kill(pid);
        int status = u_join(pid);
        if (status < 0)
            return ERR;
        u_puts("exit ");
        u_number(status);
        u_puts("\n");
    } else if (u_equal(cmd, "exit")) {
        u_exit(0);
    } else {
        if (u_equal(cmd, "run"))
            cmd = word(&arg);
        if (!*cmd)
            return ERR;
        return launch(cmd, arg);
    }
    return 0;
}

int main(const char *arg)
{
    char line[PATH_MAX + ARG_MAX];
    u_puts("OS/32 shell. Type help.\n");
    for (;;) {
        u_puts("os> ");
        readline(line, sizeof(line));
        char *rest = line;
        const char *cmd = word(&rest);
        if (*cmd) {
            int result = command(cmd, rest);
            if (result < 0) {
                u_puts("error ");
                u_number(result);
                u_puts("\n");
            }
        }
    }
}
