#include "os.h"

enum { PRODUCER = 1, CONSUMER, READER, WRITER };

static int produce_consume(const u32 *p)
{
    int sum = 0;
    for (int i = 1; i <= 12; ++i) {
        int value;
        if (p[0] == PRODUCER) {
            if (u_down(p[1]) < 0 || u_set(p[3], i) < 0 || u_up(p[2]) < 0)
                return 1;
        } else {
            if (u_down(p[2]) < 0 || u_get(p[3], &value) < 0 || u_up(p[1]) < 0)
                return 1;
            sum += value;
        }
    }
    return p[0] == CONSUMER && sum != 78;
}

static int reader_writer(const u32 *p)
{
    for (int i = 0; i < 8; ++i) {
        int count, before, after;
        if (p[0] == WRITER) {
            if (u_down(p[2]) < 0 || u_get(p[4], &before) < 0)
                return 1;
            u_sleep(1);
            if (u_set(p[4], before + 1) < 0 || u_up(p[2]) < 0)
                return 1;
            u_yield();
        } else {
            if (u_down(p[1]) < 0 || u_get(p[3], &count) < 0)
                return 1;
            if (!count && u_down(p[2]) < 0)
                return 1;
            if (u_set(p[3], count + 1) < 0 || u_up(p[1]) < 0 || u_get(p[4], &before) < 0)
                return 1;
            u_sleep(1);
            if (u_get(p[4], &after) < 0 || after != before ||
                u_down(p[1]) < 0 || u_get(p[3], &count) < 0 || u_set(p[3], count - 1) < 0)
                return 1;
            if (count == 1 && u_up(p[2]) < 0)
                return 1;
            if (u_up(p[1]) < 0)
                return 1;
            u_yield();
        }
    }
    return 0;
}

static int start(u32 role, int a, int b, int x, int y)
{
    char arg[ARG_MAX];
    u32 p[] = {role, a, b, x, y};
    u_pack(arg, p, 5);
    return u_spawn("/bin/syncdemo", arg);
}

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

    int lock = u_sem(SYNC_SEM, 1), room = u_sem(SYNC_SEM, 1);
    int readers = u_share(0), value = u_share(0), result;
    if (lock < 0 || room < 0 || readers < 0 || value < 0)
        return 1;
    int jobs[] = {
        start(READER, lock, room, readers, value),
        start(READER, lock, room, readers, value),
        start(WRITER, lock, room, readers, value)
    };
    if (group(jobs, 3) < 0 || u_get(value, &result) < 0 || result != 8)
        return 1;
    u_puts("readers/writer PASS\n");
    return 0;
}
