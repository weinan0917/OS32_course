#include "os.h"

// 按进程表下标取各进程的状态、阻塞原因及信息
static void ps(void)
{
    static const char *const states[] = {"free", "ready", "run", "block", "zombie"};
    static const char *const reasons[] = {"-", "sleep", "child", "sync", "park"};
    u_puts("PID PPID STATE WAIT PAGES NAME\n");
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
        u_puts(" ");
        u_puts(p.name);
        u_puts("\n");
    }
}

// 创建子进程执行程序name
static int launch(const char *name)
{
    int pid = u_spawn(name, "");
    if (pid < 0)
        return ERR;
    return u_join(pid);
}

// 按表中次序执行测试程序，收回子进程后再运行下一项
int main(const char *arg)
{
    static const char *const tests[] = {
        "/bin/proctest", "/bin/syncdemo", "/bin/deadlock",
        "/bin/vmtest", "/bin/vmtest", "/bin/fstest"
    };
    int passed = 0;
    int count = sizeof(tests) / sizeof(tests[0]);
    u_puts("OS/32 automatic tests   PID 1: init\n");
    for (int i = 0; i < count; ++i) {
        u_puts("[");
        u_number(i + 1);
        u_puts("] ");
        u_puts(tests[i]);
        u_puts("\n");
        int status = launch(tests[i]);
        if (status == 0)
            ++passed;
        else {
            u_puts("FAIL exit ");
            u_number(status);
            u_puts("\n");
        }
    }
    ps();
    u_puts("RESULT ");
    u_number(passed);
    u_puts("/");
    u_number(count);
    u_puts(passed == count ? " PASS\n" : " FAIL\n");
    return passed != count;
}
