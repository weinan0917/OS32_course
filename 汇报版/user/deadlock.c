#include "os.h"

enum { LOCK_WORKER = 1, BANK_WORKER };

// 先取第一把锁并通知父进程，等父进程放行后再申请第二把锁
static int lock_worker(const u32 *p)
{
    if (u_down(p[1]) < 0 || u_up(p[3]) < 0 || u_down(p[4]) < 0 ||
        u_down(p[2]) < 0)
        return 1;
    return u_up(p[2]) < 0 || u_up(p[1]) < 0;
}

// 子进程声明最多要2份，先取1份，收到resume信号后归还
static int bank_worker(const u32 *p)
{
    const u32 max[] = {2, 0, 0}, one[] = {1, 0, 0};
    int granted = u_claim(max) == 0 && u_request(one) == 0;
    if (u_up(p[1]) < 0 || !granted || u_down(p[2]) < 0)
        return 1;
    return u_release(one) < 0;
}

// 将5个整数合成参数串，启动同一程序的子进程
static int launch(const u32 *p)
{
    char arg[ARG_MAX];
    u_pack(arg, p, 5);
    return u_spawn("/bin/deadlock", arg);
}

// 验证银行家算法，只申请第一类资源，共3份，父进程最多要3份，子进程最多要2份
static int banker(void)
{
    const u32 max[] = {3, 0, 0}, one[] = {1, 0, 0}, two[] = {2, 0, 0};
    int ready = u_sem(SYNC_SEM, 0), resume = u_sem(SYNC_SEM, 0);
    if (ready < 0 || resume < 0 || u_claim(max) < 0 || u_request(one) < 0)
        return ERR;
    u32 p[] = {BANK_WORKER, ready, resume, 0, 0};
    int child = launch(p);
    if (child < 0)
        return ERR;
    if (u_down(ready) < 0)
        return ERR;
    // 父子各持1份，若将最后1份分给父进程，双方都还差1份，申请应返回AGAIN
    int denied = u_request(one);
    u_up(resume);  // 通知子进程归还资源，父进程再申请2份
    if (u_join(child) || denied != AGAIN || u_request(two) < 0 || u_release(max) < 0)
        return ERR;
    u_semclose(ready);
    u_semclose(resume);
    return 0;
}

// 验证有序锁，先取大编号再取小编号应失败，按编号递增申请应成功
static int ordered(void)
{
    int low = u_sem(SYNC_ORDERED, 1), high = u_sem(SYNC_ORDERED, 1);
    if (low < 0 || high < 0 || u_down(high) < 0 || u_down(low) != ERR || u_up(high) < 0)
        return ERR;
    if (u_down(low) < 0 || u_down(high) < 0 || u_up(high) < 0 || u_up(low) < 0)
        return ERR;
    u_semclose(low);
    u_semclose(high);
    return 0;
}

// 验证等待环检测和解除，使两个子进程按相反次序申请同一对锁
static int recover(void)
{
    int left = u_sem(SYNC_DETECT, 1), right = u_sem(SYNC_DETECT, 1);
    int ready = u_sem(SYNC_SEM, 0), gate = u_sem(SYNC_SEM, 0);
    if (left < 0 || right < 0 || ready < 0 || gate < 0)
        return ERR;
    u32 p[] = {LOCK_WORKER, left, right, ready, gate};
    int a = launch(p);
    // 第二个子进程先取右锁，再取左锁
    p[1] = right;
    p[2] = left;
    int b = launch(p);
    if (a < 0 || b < 0 || u_down(ready) < 0 || u_down(ready) < 0)
        return ERR;
    // 等两个子进程各持一把锁后再放行
    u_up(gate);
    u_up(gate);
    int x = u_join(a), y = u_join(b);
    return ((x == DEADLOCK_EXIT && y == 0) || (y == DEADLOCK_EXIT && x == 0)) ? 0 : ERR;  // 形成等待环的进程退出码为125，另一进程正常退出
}

// 按参数区分子进程任务，父进程依次测试死锁避免、预防和解除
int main(const char *arg)
{
    if (*arg) {
        u32 p[5];
        if (u_unpack(arg, p, 5) < 0)
            return 1;
        return p[0] == LOCK_WORKER ? lock_worker(p) : bank_worker(p);
    }
    if (banker() < 0 || ordered() < 0 || recover() < 0) {
        u_puts("deadlock FAIL\n");
        return 1;
    }
    u_puts("deadlock PASS: banker, lock ordering, cycle recovery\n");
    return 0;
}
