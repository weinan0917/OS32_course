#include "kernel.h"

#ifdef OS_SELFTEST
static void *allocated[IDENTITY_MB * 1024 * 1024u / PAGE];

void memory_selftest(void)
{
    u32 initial = buddy_free_pages();
    u32 largest = BUDDY_MAX_ORDER;
    void *block = 0;
    for (;;) {
        block = buddy_alloc(largest);
        if (block)
            break;
        if (!largest)
            panic("buddy selftest: empty allocator");
        --largest;
    }
    if ((u32)block & ((PAGE << largest) - 1))
        panic("buddy selftest: block alignment");
    buddy_free(block, largest);

    /* Exhaust order zero so the final large block requires actual coalescing. */
    u32 count = 0;
    while ((block = buddy_alloc(0))) {
        allocated[count] = block;
        u32 *words = block;
        words[0] = count;
        words[PAGE / sizeof(u32) - 1] = ~count;
        ++count;
    }
    if (count != initial || buddy_free_pages())
        panic("buddy selftest: page accounting");
    for (u32 i = 0; i < count; ++i) {
        u32 *words = allocated[i];
        if (words[0] != i || words[PAGE / sizeof(u32) - 1] != ~i)
            panic("buddy selftest: overlapping pages");
    }
    for (u32 parity = 0; parity < 2; ++parity)
        for (u32 i = parity; i < count; i += 2)
            buddy_free(allocated[i], 0);
    block = buddy_alloc(largest);
    if (!block)
        panic("buddy selftest: coalescing");
    buddy_free(block, largest);
    if (buddy_free_pages() != initial)
        panic("buddy selftest: leaked pages");
    console_write("buddy PASS: split, exhaust, disjoint pages, coalesce, accounting\n");
}
#endif
