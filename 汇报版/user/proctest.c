#include "os.h"

// 查找进程pid，状态和阻塞原因均符合时返回1
static int state(int pid, int expected, int reason)
{
    for (u32 slot = 1; slot < PROC_MAX; ++slot) {
        struct proc_info p;
        if (u_ps(slot, &p) == 0 && p.pid == pid)
            return p.state == expected && p.reason == reason;
    }
    return 0;
}

// 子进程按参数执行挂起测试或抢占测试
static int worker(const char *arg)
{
    if (*arg == 'p') {
        u_puts("child is parking\n");
        return u_park() == 0 ? 23 : 1;  // 被唤醒后退出，父进程应读到退出码23
    }
    u32 params[2];  // 依次为子进程序号和共享整数编号
    if (u_unpack(arg, params, 2) < 0)
        return 1;
    int n = 0;
    // 1号子进程写1后等2，2号子进程读到1后写2，均不主动让出CPU
    if (params[0] == 2) {
        u32 start = u_ticks();
        do {
            if (u_get(params[1], &n) < 0)
                return 1;
            if (n == 1)
                return u_set(params[1], 2) < 0;
        } while (u_ticks() - start < 500);  // 超过500个时钟周期仍未读到1则测试失败
    } else {
        if (u_set(params[1], 1) < 0)
            return 1;
        u32 start = u_ticks();
        do {
            if (u_get(params[1], &n) < 0)
                return 1;
            if (n == 2)
                return 0;
        } while (u_ticks() - start < 500);
    }
    return 1;
}

// 等待子进程进入挂起状态，避免在其调用park前发出wake
static int wait_parked(int pid)
{
    for (u32 i = 0; i < 100; ++i) {
        if (state(pid, P_BLOCKED, W_PARK))
            return 0;
        u_sleep(1);
    }
    return ERR;
}

// 测试进程创建、挂起、唤醒、终止和退出状态回收
static int lifecycle(void)
{
    int child = u_spawn("/bin/proctest", "park");
    if (child < 0)
        return ERR;
    if (wait_parked(child) < 0 || u_wake(child) < 0) {
        u_kill(child);
        u_join(child);
        return ERR;
    }
    // 检查被唤醒的子进程是否正常返回23
    if (u_join(child) != 23)
        return ERR;
    // 再创建一个子进程，挂起后强制终止，检查退出码是否为137
    child = u_spawn("/bin/proctest", "park");
    if (child < 0)
        return ERR;
    if (u_stop(child) == 0 && state(child, P_BLOCKED, W_PARK)) {
        u_kill(child);
        return u_join(child) == 137 ? 0 : ERR;
    }
    // 若子进程已经自行挂起，直接终止该进程
    if (wait_parked(child) == 0 && u_kill(child) == 0)
        return u_join(child) == 137 ? 0 : ERR;
    u_kill(child);
    u_join(child);
    return ERR;
}

// 测试时间片轮转
static int preemption(void)
{
    int shared = u_share(0);
    if (shared < 0)
        return ERR;
    char arg[ARG_MAX];
    u32 parameters[] = {1, shared};
    u_pack(arg, parameters, 2);
    int a = u_spawn("/bin/proctest", arg);
    parameters[0] = 2;
    u_pack(arg, parameters, 2);
    int b = u_spawn("/bin/proctest", arg);
    // 两个子进程都创建后再等待，避免第一个进程等不到另一个进程写2
    int first = a < 0 ? ERR : u_join(a);
    int second = b < 0 ? ERR : u_join(b);
    u_shareclose(shared);
    return first == 0 && second == 0 ? 0 : ERR;
}


int main(const char *arg)
{
    if (*arg)
        return worker(arg);
    if (lifecycle() < 0 || preemption() < 0) {
        u_puts("proctest FAIL\n");
        return 1;
    }
    u_puts("proctest PASS: spawn, park, wake, exit, kill, wait, RR\n");
    return 0;
}
