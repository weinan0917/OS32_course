#include "os.h"

enum { LOCK_WORKER = 1, BANK_WORKER };

static int lock_worker(const u32 *p)
{
    if (u_down(p[1]) < 0 || u_up(p[3]) < 0 || u_down(p[4]) < 0 ||
        u_down(p[2]) < 0)
        return 1;
    return u_up(p[2]) < 0 || u_up(p[1]) < 0;
}

static int bank_worker(const u32 *p)
{
    const u32 max[] = {2, 0, 0}, one[] = {1, 0, 0};
    int granted = u_claim(max) == 0 && u_request(one) == 0;
    if (u_up(p[1]) < 0 || !granted || u_down(p[2]) < 0)
        return 1;
    return u_release(one) < 0;
}

static int launch(const u32 *p)
{
    char arg[ARG_MAX];
    u_pack(arg, p, 5);
    return u_spawn("/bin/deadlock", arg);
}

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
    int denied = u_request(one);
    u_up(resume);
    if (u_join(child) || denied != AGAIN || u_request(two) < 0 || u_release(max) < 0)
        return ERR;
    u_semclose(ready);
    u_semclose(resume);
    return 0;
}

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

static int recover(void)
{
    int left = u_sem(SYNC_DETECT, 1), right = u_sem(SYNC_DETECT, 1);
    int ready = u_sem(SYNC_SEM, 0), gate = u_sem(SYNC_SEM, 0);
    if (left < 0 || right < 0 || ready < 0 || gate < 0)
        return ERR;
    u32 p[] = {LOCK_WORKER, left, right, ready, gate};
    int a = launch(p);
    p[1] = right;
    p[2] = left;
    int b = launch(p);
    if (a < 0 || b < 0 || u_down(ready) < 0 || u_down(ready) < 0)
        return ERR;
    u_up(gate);
    u_up(gate);
    int x = u_join(a), y = u_join(b);
    return ((x == DEADLOCK_EXIT && y == 0) || (y == DEADLOCK_EXIT && x == 0)) ? 0 : ERR;
}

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
