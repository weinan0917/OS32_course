#include "os.h"

enum { PRODUCER = 1, CONSUMER, READER, WRITER };

// 单缓冲区生产者消费者，p[1]为空位数，p[2]为产品数，p[3]为共享整数编号
static int produce_consume(const u32 *p)
{
    int sum = 0;
    for (int i = 1; i <= 12; ++i) {
        int value;
        if (p[0] == PRODUCER) {
            // 先申请空位，写入数据后通知消费者
            if (u_down(p[1]) < 0 || u_set(p[3], i) < 0 || u_up(p[2]) < 0)
                return 1;
        } else {
            // 归还空位
            if (u_down(p[2]) < 0 || u_get(p[3], &value) < 0 || u_up(p[1]) < 0)
                return 1;
            sum += value;
        }
    }
    return p[0] == CONSUMER && sum != 78;
}

// 读者写者问题，p[1]保护读者数p[3]，p[2]控制对共享数据p[4]的访问
static int reader_writer(const u32 *p)
{
    for (int i = 0; i < 8; ++i) {
        int count, before, after;
        if (p[0] == WRITER) {
            if (u_down(p[2]) < 0 || u_get(p[4], &before) < 0)
                return 1;
            u_sleep(1);  // 写者持有资源时睡眠1个周期
            if (u_set(p[4], before + 1) < 0 || u_up(p[2]) < 0)
                return 1;
            u_yield();
        } else {
            if (u_down(p[1]) < 0 || u_get(p[3], &count) < 0)
                return 1;
            // 第一个读者申请资源
            if (!count && u_down(p[2]) < 0)
                return 1;
            if (u_set(p[3], count + 1) < 0 || u_up(p[1]) < 0 || u_get(p[4], &before) < 0)
                return 1;
            u_sleep(1);  // 两次读取之间让出CPU，检查有无写者修改数据
            if (u_get(p[4], &after) < 0 || after != before ||
                u_down(p[1]) < 0 || u_get(p[3], &count) < 0 || u_set(p[3], count - 1) < 0)
                return 1;
            // 最后一个读者退出时归还资源
            if (count == 1 && u_up(p[2]) < 0)
                return 1;
            if (u_up(p[1]) < 0)
                return 1;
            u_yield();
        }
    }
    return 0;
}

// 将进程、信号量和共享整数编号组成参数串，创建子进程
static int start(u32 role, int a, int b, int x, int y)
{
    char arg[ARG_MAX];
    u32 p[] = {role, a, b, x, y};
    u_pack(arg, p, 5);
    return u_spawn("/bin/syncdemo", arg);
}

// 等待一组子进程退出，有进程失败时终止并回收其余进程
static int group(const int *pids, u32 count)
{
    int failed = 0;
    for (u32 i = 0; i < count; ++i)
        failed |= pids[i] < 0;
    for (u32 i = 0; i < count; ++i) {
        struct wait_info event;
        if (!failed && (u_wait(WAIT_ANY, &event) < 0 || event.status))
            failed = 1;
        if (failed) {
            for (u32 j = 0; j < count; ++j)
                if (pids[j] >= 0)
                    u_kill(pids[j]);
            for (u32 j = 0; j < count; ++j)
                if (pids[j] >= 0)
                    u_join(pids[j]);
            return ERR;
        }
    }
    return 0;
}

int main(const char *arg)
{
    if (*arg) {
        u32 p[5];
        if (u_unpack(arg, p, 5) < 0)
            return 1;
        return p[0] <= CONSUMER ? produce_consume(p) : reader_writer(p);
    }
    // 初始缓冲区为空，空位数为1，产品数为0
    int empty = u_sem(SYNC_SEM, 1), full = u_sem(SYNC_SEM, 0), slot = u_share(0);
    if (empty < 0 || full < 0 || slot < 0)
        return 1;
    int pc[] = {start(PRODUCER, empty, full, slot, 0), start(CONSUMER, empty, full, slot, 0)};
    if (group(pc, 2) < 0)
        return 1;
    u_semclose(empty);
    u_semclose(full);
    u_shareclose(slot);
    u_puts("producer/consumer PASS\n");

    // 申请和归还room的读者可能不同，故用信号量而不用要求持有者释放的互斥锁
    int lock = u_sem(SYNC_SEM, 1), room = u_sem(SYNC_SEM, 1);
    int readers = u_share(0), value = u_share(0), result;
    if (lock < 0 || room < 0 || readers < 0 || value < 0)
        return 1;
    int jobs[] = {
        start(READER, lock, room, readers, value),
        start(READER, lock, room, readers, value),
        start(WRITER, lock, room, readers, value)
    };
    // 一个写者每次加1，写8次后共享值应为8
    if (group(jobs, 3) < 0 || u_get(value, &result) < 0 || result != 8)
        return 1;
    u_puts("readers/writer PASS\n");
    return 0;
}
