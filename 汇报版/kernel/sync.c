#include "kernel.h"

#define SYNC_MAX 32  // 最多32个同步对象
#define SHARE_MAX 32  // 最多32个共享整数

// 信号量和互斥锁共用的同步对象
struct sync_object {
    i32 id, creator;  // 对象编号、创建进程号
    u32 mode, count;  // 同步方式、剩余许可数
    struct process *holder;  // 互斥锁持有者，计数信号量不记录持有者
};

// 共享整数，进程通过编号读写内核中同一个值
struct shared_value {
    i32 id, creator, value;
};

static struct sync_object objects[SYNC_MAX];
static struct shared_value values[SHARE_MAX];
static u32 next_sync = 1, next_shared = 1;  // 编号从1开始，0表示空表项
static const u32 total[3] = { 3, 3, 2 };  // 三类资源总量
static u32 available[3] = { 3, 3, 2 };  // 三类资源当前可用量

// 按id查找同步对象，未找到返回空指针
static struct sync_object *object(i32 id)
{
    if (id <= 0)
        return 0;
    for (u32 i = 0; i < SYNC_MAX; ++i)
        if (objects[i].id == id)
            return &objects[i];
    return 0;
}

// 创建同步对象，返回对象编号，互斥锁初值只能为1
int sync_new(u32 mode, u32 value)
{
    if (mode > SYNC_DETECT || (mode != SYNC_SEM && value != 1) ||
        value > 0x7fffffff)
        return ERR;
    for (u32 i = 0; i < SYNC_MAX; ++i) {
        if (!objects[i].id) {
            objects[i] = (struct sync_object){next_sync++, current->pid, mode, value, 0};
            return objects[i].id;
        }
    }
    return ERR;
}

// 在等待id的进程中取阻塞序号最小的进程
static struct process *oldest_waiter(i32 id)
{
    struct process *first = 0;
    for (u32 i = 1; i < PROC_MAX; ++i) {
        struct process *p = &processes[i];
        if (p->state == P_BLOCKED && p->reason == W_SYNC && p->wait_value == (u32)id &&
            (!first || p->wait_order < first->wait_order))
            first = p;
    }
    return first;
}

// 将许可交给最先阻塞的进程，无进程等待时才将count加1
static int give_permit(struct sync_object *s)
{
    struct process *p = oldest_waiter(s->id);
    if (s->mode != SYNC_SEM)
        s->holder = p;  // 互斥锁同时更换持有者
    if (p) {
        p->frame->eax = 0;  // 将等待进程的系统调用返回值置0
        proc_ready(p);
    } else {
        if (s->count == 0x7fffffff)
            return ERR;
        ++s->count;
    }
    return 0;
}

// 沿持有者等待的锁逐个查找，回到当前进程时构成等待环
static int closes_cycle(struct process *holder)
{
    while (holder) {
        if (holder == current)
            return 1;
        if (holder->state != P_BLOCKED || holder->reason != W_SYNC)
            return 0;
        struct sync_object *waiting = object(holder->wait_value);
        holder = waiting ? waiting->holder : 0;  // 取下一把锁的持有者
    }
    return 0;
}

// 申请信号量或互斥锁，许可不足时阻塞当前进程
int sync_wait(i32 id)
{
    struct sync_object *s = object(id);
    if (!s || s->holder == current)
        return ERR;
    // 持锁时只能申请同类锁，有序锁还要求按编号递增申请
    if (s->mode != SYNC_SEM) {
        for (u32 i = 0; i < SYNC_MAX; ++i)
            if (objects[i].holder == current &&
                (objects[i].mode != s->mode || (s->mode == SYNC_ORDERED && objects[i].id >= id)))
                return ERR;
    }
    // 有可用许可，扣减计数后直接返回
    if (s->count) {
        --s->count;
        if (s->mode != SYNC_SEM)
            s->holder = current;
        return 0;
    }
    if (s->mode == SYNC_DETECT && closes_cycle(s->holder)) {
        proc_exit(current, DEADLOCK_EXIT);  // 检测到等待环，终止本次请求的进程并释放其持有的锁
        return ERR;
    }
    proc_block(W_SYNC, id);  // 记录等待的对象编号，得到许可后才继续执行
    return 0;
}

// 归还一个许可，互斥锁只能由持有者释放
int sync_post(i32 id)
{
    struct sync_object *s = object(id);
    if (!s || (s->mode != SYNC_SEM && s->holder != current))
        return ERR;
    return give_permit(s);
}

// 撤销同步对象，唤醒所有等待进程并使其返回ERR
static void close(struct sync_object *s)
{
    struct process *p;
    while ((p = oldest_waiter(s->id))) {
        p->frame->eax = ERR;
        proc_ready(p);
    }
    *s = (struct sync_object){0};
}

// 创建者主动关闭同步对象，仍有人持锁或等待时返回BUSY
int sync_close(i32 id)
{
    struct sync_object *s = object(id);
    if (!s || s->creator != current->pid)
        return ERR;
    if (s->holder || oldest_waiter(id))
        return BUSY;
    close(s);
    return 0;
}

// 按编号查找共享整数
static struct shared_value *share(i32 id)
{
    if (id <= 0)
        return 0;
    for (u32 i = 0; i < SHARE_MAX; ++i)
        if (values[i].id == id)
            return &values[i];
    return 0;
}

// 创建初值为value的共享整数，成功返回编号
int share_new(i32 value)
{
    for (u32 i = 0; i < SHARE_MAX; ++i) {
        if (!values[i].id) {
            values[i] = (struct shared_value){next_shared++, current->pid, value};
            return values[i].id;
        }
    }
    return ERR;
}

// 读取编号为id的共享整数，结果写入value指向的地址
int share_get(i32 id, i32 *value)
{
    struct shared_value *s = share(id);
    if (!s)
        return ERR;
    *value = s->value;
    return 0;
}

// 将编号为id的共享整数改为value
int share_set(i32 id, i32 value)
{
    struct shared_value *s = share(id);
    if (!s)
        return ERR;
    s->value = value;
    return 0;
}

// 由创建进程释放共享整数表项
int share_close(i32 id)
{
    struct shared_value *s = share(id);
    if (!s || s->creator != current->pid)
        return ERR;
    s->id = 0;
    return 0;
}

// 进程退出时撤销自己创建的对象，释放所持的其他互斥锁并归还资源
void sync_exit(struct process *p)
{
    for (u32 i = 0; i < SYNC_MAX; ++i) {
        struct sync_object *s = &objects[i];
        if (!s->id)
            continue;
        if (s->creator == p->pid)
            close(s);
        else if (s->holder == p)
            give_permit(s);
    }
    for (u32 i = 0; i < SHARE_MAX; ++i)
        if (values[i].creator == p->pid)
            values[i].id = 0;
    for (u32 i = 0; i < 3; ++i) {
        available[i] += p->allocation[i];
        p->allocation[i] = p->max_claim[i] = 0;
    }
}

// 银行家算法安全性检查，能找到安全序列返回1，否则返回0
static int has_safe_sequence(void)
{
    u8 done[PROC_MAX] = {0};  // 标记已模拟完成的进程
    u32 work[3];
    u32 unfinished = 0;
    memcpy(work, available, sizeof(work));  // 用work模拟分配，不改变实际可用量
    for (u32 i = 1; i < PROC_MAX; ++i) {
        int state = processes[i].state;
        done[i] = state == P_FREE || state == P_ZOMBIE;  // 跳过空闲和已退出的进程
        unfinished += !done[i];
    }
    while (unfinished) {
        u32 before = unfinished;
        for (u32 i = 1; i < PROC_MAX; ++i) {
            struct process *p = &processes[i];
            if (done[i])
                continue;
            u32 r = 0;
            // 逐项比较剩余需求量max_claim-allocation和可用量work
            while (r < 3 && p->max_claim[r] - p->allocation[r] <= work[r])
                ++r;
            if (r != 3)
                continue;
            // 假设该进程运行结束，将其原来占有的三类资源归还给work
            for (r = 0; r < 3; ++r)
                work[r] += p->allocation[r];
            done[i] = 1;
            --unfinished;
        }
        // 一轮扫描后未完成进程数不变，说明找不到安全序列
        if (before == unfinished)
            return 0;
    }
    return 1;
}

// 声明各类资源的最大需求量，不能超过总量或小于已分配量
int banker_claim(const u32 *claim)
{
    for (u32 i = 0; i < 3; ++i)
        if (claim[i] > total[i] || claim[i] < current->allocation[i])
            return ERR;
    u32 old[3];
    memcpy(old, current->max_claim, sizeof(old));
    memcpy(current->max_claim, claim, sizeof(old));
    if (has_safe_sequence())
        return 0;
    memcpy(current->max_claim, old, sizeof(old));  // 新声明不安全，恢复原来的最大需求量
    return AGAIN;
}

// 归还amount中指定的三类资源，全部检查通过后再改分配表
int banker_release(const u32 *amount)
{
    for (u32 i = 0; i < 3; ++i)
        if (amount[i] > current->allocation[i])
            return ERR;
    for (u32 i = 0; i < 3; ++i) {
        available[i] += amount[i];
        current->allocation[i] -= amount[i];
    }
    return 0;
}

// 按请求量试分配资源，分配后安全则返回0，否则撤销本次分配
int banker_request(const u32 *amount)
{
    // 请求量超过剩余需求量时返回ERR
    for (u32 i = 0; i < 3; ++i)
        if (amount[i] > current->max_claim[i] - current->allocation[i])
            return ERR;
    // 可用量不足时返回AGAIN，进程可稍后重新申请
    for (u32 i = 0; i < 3; ++i)
        if (amount[i] > available[i])
            return AGAIN;
    // 从可用量中扣除请求量，加到当前进程已分配量中
    for (u32 i = 0; i < 3; ++i) {
        available[i] -= amount[i];
        current->allocation[i] += amount[i];
    }
    if (has_safe_sequence())
        return 0;
    banker_release(amount);  // 找不到安全序列，归还本次试分配的资源
    return AGAIN;
}
