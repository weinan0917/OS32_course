#include "kernel.h"

#define FRAME_COUNT (IDENTITY_MB * 1024 * 1024u / PAGE)
#define UNLINKED (-2)
#define ALLOCATED (-1)

_Static_assert((1u << BUDDY_MAX_ORDER) == FRAME_COUNT, "buddy address range");

struct e820 {
    u64 base, size;
    u32 type, attr;
} __attribute__((packed));

/* Block bookkeeping contains free-list links and orders only. */
struct buddy_block {
    i32 next, previous, order;
};

static struct buddy_block blocks[FRAME_COUNT];
static i32 free_lists[BUDDY_MAX_ORDER + 1];
static u8 available[FRAME_COUNT];
static u32 free_pages;
extern char __kernel_end[];

static void add_block(u32 index, u32 order)
{
    struct buddy_block *block = &blocks[index];
    block->order = order;
    block->previous = -1;
    block->next = free_lists[order];
    if (block->next >= 0)
        blocks[block->next].previous = index;
    free_lists[order] = index;
}

static void remove_block(u32 index, u32 order)
{
    struct buddy_block *block = &blocks[index];
    if (block->previous >= 0)
        blocks[block->previous].next = block->next;
    else
        free_lists[order] = block->next;
    if (block->next >= 0)
        blocks[block->next].previous = block->previous;
    block->order = UNLINKED;
}

void buddy_free(void *address, u32 order)
{
    u32 index = (u32)address / PAGE;
    free_pages += 1u << order;
    blocks[index].order = UNLINKED;
    while (order < BUDDY_MAX_ORDER) {
        u32 partner = index ^ (1u << order);
        if (blocks[partner].order != (i32)order)
            break;
        remove_block(partner, order);
        if (partner < index)
            index = partner;
        ++order;
    }
    add_block(index, order);
}

void *buddy_alloc(u32 order)
{
    if (order > BUDDY_MAX_ORDER)
        return 0;
    u32 found = order;
    while (found <= BUDDY_MAX_ORDER && free_lists[found] < 0)
        ++found;
    if (found > BUDDY_MAX_ORDER)
        return 0;
    u32 index = free_lists[found];
    remove_block(index, found);
    while (found > order) {
        --found;
        add_block(index + (1u << found), found);
    }
    blocks[index].order = ALLOCATED;
    free_pages -= 1u << order;
    return (void *)(index * PAGE);
}

u32 buddy_free_pages(void)
{
    return free_pages;
}

static void memory_range(const struct e820 *entry, int usable)
{
    u64 limit = (u64)FRAME_COUNT * PAGE;
    if (!entry->size || entry->base >= limit)
        return;
    u64 end = entry->base + (entry->size > limit - entry->base
                            ? limit - entry->base : entry->size);
    u32 first = usable ? (entry->base + PAGE - 1) / PAGE : entry->base / PAGE;
    u32 last = usable ? end / PAGE : (end + PAGE - 1) / PAGE;
    for (u32 i = first; i < last; ++i)
        if (i * PAGE >= (u32)__kernel_end)
            available[i] = usable;
}

void buddy_init(void)
{
    for (u32 i = 0; i <= BUDDY_MAX_ORDER; ++i)
        free_lists[i] = -1;
    for (u32 i = 0; i < FRAME_COUNT; ++i)
        blocks[i].order = UNLINKED;
    u32 count = *(volatile u32 *)0x5000;
    const struct e820 *map = (const void *)0x5004;
    for (u32 i = 0; i < count; ++i)
        if (map[i].type == 1)
            memory_range(&map[i], 1);
    for (u32 i = 0; i < count; ++i)
        if (map[i].type != 1)
            memory_range(&map[i], 0);
    for (u32 i = 0; i < FRAME_COUNT; ++i)
        if (available[i])
            buddy_free((void *)(i * PAGE), 0);
}
