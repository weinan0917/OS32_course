#include "kernel.h"

#define SYNC_MAX 32
#define SHARE_MAX 32

struct sync_object {
    i32 id, creator;
    u32 mode, count;
    struct process *holder;
};

struct shared_value {
    i32 id, creator, value;
};

static struct sync_object objects[SYNC_MAX];
static struct shared_value values[SHARE_MAX];
static u32 next_sync = 1, next_shared = 1;
static const u32 total[3] = { 3, 3, 2 };
static u32 available[3] = { 3, 3, 2 };

static struct sync_object *object(i32 id)
{
    if (id <= 0)
        return 0;
    for (u32 i = 0; i < SYNC_MAX; ++i)
        if (objects[i].id == id)
            return &objects[i];
    return 0;
}

int sync_new(u32 mode, u32 value)
{
    if (mode > SYNC_DETECT || (mode != SYNC_SEM && value != 1) ||
        value > 0x7fffffff || next_sync > 0x7fffffff)
        return ERR;
    for (u32 i = 0; i < SYNC_MAX; ++i) {
        if (!objects[i].id) {
            objects[i] = (struct sync_object){next_sync++, current->pid, mode, value, 0};
            return objects[i].id;
        }
    }
    return ERR;
}

static struct process *first_waiter(i32 id)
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

static int post(struct sync_object *s)
{
    struct process *p = first_waiter(s->id);
    if (s->mode != SYNC_SEM)
        s->holder = p;
    if (p) {
        /* Transfer the permit directly to the waiter before making it ready. */
        p->frame->eax = 0;
        proc_ready(p);
    } else {
        if (s->count == 0x7fffffff)
            return ERR;
        ++s->count;
    }
    return 0;
}

static int closes_cycle(struct process *holder)
{
    while (holder) {
        if (holder == current)
            return 1;
        if (holder->state != P_BLOCKED || holder->reason != W_SYNC)
            return 0;
        struct sync_object *waiting = object(holder->wait_value);
        holder = waiting ? waiting->holder : 0;
    }
    return 0;
}

int sync_wait(i32 id)
{
    struct sync_object *s = object(id);
    if (!s || s->holder == current)
        return ERR;
    if (s->mode != SYNC_SEM) {
        for (u32 i = 0; i < SYNC_MAX; ++i)
            if (objects[i].holder == current &&
                (objects[i].mode != s->mode || (s->mode == SYNC_ORDERED && objects[i].id >= id)))
                return ERR;
    }
    if (s->count) {
        --s->count;
        if (s->mode != SYNC_SEM)
            s->holder = current;
        return 0;
    }
    if (s->mode == SYNC_DETECT && closes_cycle(s->holder)) {
        proc_exit(current, DEADLOCK_EXIT);
        return ERR;
    }
    proc_block(W_SYNC, id);
    return 0;
}

int sync_post(i32 id)
{
    struct sync_object *s = object(id);
    if (!s || (s->mode != SYNC_SEM && s->holder != current))
        return ERR;
    return post(s);
}

static void close(struct sync_object *s)
{
    struct process *p;
    while ((p = first_waiter(s->id))) {
        p->frame->eax = ERR;
        proc_ready(p);
    }
    *s = (struct sync_object){0};
}

int sync_close(i32 id)
{
    struct sync_object *s = object(id);
    if (!s || s->creator != current->pid)
        return ERR;
    if (s->holder || first_waiter(id))
        return BUSY;
    close(s);
    return 0;
}

static struct shared_value *share(i32 id)
{
    if (id <= 0)
        return 0;
    for (u32 i = 0; i < SHARE_MAX; ++i)
        if (values[i].id == id)
            return &values[i];
    return 0;
}

int share_new(i32 value)
{
    if (next_shared > 0x7fffffff)
        return ERR;
    for (u32 i = 0; i < SHARE_MAX; ++i) {
        if (!values[i].id) {
            values[i] = (struct shared_value){next_shared++, current->pid, value};
            return values[i].id;
        }
    }
    return ERR;
}

int share_get(i32 id, i32 *value)
{
    struct shared_value *s = share(id);
    if (!s)
        return ERR;
    *value = s->value;
    return 0;
}

int share_set(i32 id, i32 value)
{
    struct shared_value *s = share(id);
    if (!s)
        return ERR;
    s->value = value;
    return 0;
}

int share_close(i32 id)
{
    struct shared_value *s = share(id);
    if (!s || s->creator != current->pid)
        return ERR;
    s->id = 0;
    return 0;
}

void sync_exit(struct process *p)
{
    for (u32 i = 0; i < SYNC_MAX; ++i) {
        struct sync_object *s = &objects[i];
        if (!s->id)
            continue;
        if (s->creator == p->pid)
            close(s);
        else if (s->holder == p)
            post(s);
    }
    for (u32 i = 0; i < SHARE_MAX; ++i)
        if (values[i].creator == p->pid)
            values[i].id = 0;
    for (u32 i = 0; i < 3; ++i) {
        available[i] += p->allocation[i];
        p->allocation[i] = p->max_claim[i] = 0;
    }
}

static int safe(void)
{
    u8 done[PROC_MAX] = {0};
    u32 work[3];
    u32 unfinished = 0;
    memcpy(work, available, sizeof(work));
    for (u32 i = 1; i < PROC_MAX; ++i) {
        int state = processes[i].state;
        done[i] = state == P_FREE || state == P_ZOMBIE;
        unfinished += !done[i];
    }
    while (unfinished) {
        u32 before = unfinished;
        for (u32 i = 1; i < PROC_MAX; ++i) {
            struct process *p = &processes[i];
            if (done[i])
                continue;
            u32 r = 0;
            while (r < 3 && p->max_claim[r] - p->allocation[r] <= work[r])
                ++r;
            if (r != 3)
                continue;
            for (r = 0; r < 3; ++r)
                work[r] += p->allocation[r];
            done[i] = 1;
            --unfinished;
        }
        if (before == unfinished)
            return 0;
    }
    return 1;
}

int banker_claim(const u32 *claim)
{
    for (u32 i = 0; i < 3; ++i)
        if (claim[i] > total[i] || claim[i] < current->allocation[i])
            return ERR;
    u32 old[3];
    memcpy(old, current->max_claim, sizeof(old));
    memcpy(current->max_claim, claim, sizeof(old));
    if (safe())
        return 0;
    memcpy(current->max_claim, old, sizeof(old));
    return AGAIN;
}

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

int banker_request(const u32 *amount)
{
    for (u32 i = 0; i < 3; ++i)
        if (amount[i] > current->max_claim[i] - current->allocation[i])
            return ERR;
    for (u32 i = 0; i < 3; ++i)
        if (amount[i] > available[i])
            return AGAIN;
    for (u32 i = 0; i < 3; ++i) {
        available[i] -= amount[i];
        current->allocation[i] += amount[i];
    }
    if (safe())
        return 0;
    banker_release(amount);
    return AGAIN;
}
