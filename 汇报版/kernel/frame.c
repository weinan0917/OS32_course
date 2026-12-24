#include "kernel.h"

#define FRAME_COUNT (IDENTITY_MB * 1024 * 1024u / PAGE)  // 管理的页框总数

// loader在0x5004开始存放E820条目
struct e820 {
    u64 base, size;  // 起始物理地址、字节数
    u32 type, attr;  // 类型、属性
} __attribute__((packed));

static u8 available[FRAME_COUNT];  // 初始化时标记可用页
static u32 free_pages;  // 空闲页总数
extern char __kernel_end[];

static u16 free_stack[FRAME_COUNT];

static void mark_e820_range(const struct e820 *entry, int usable)
{
    u64 limit = (u64)FRAME_COUNT * PAGE;
    if (!entry->size || entry->base >= limit)
        return;
    u64 end = entry->base + (entry->size > limit - entry->base
                            ? limit - entry->base : entry->size);
    // 页号范围为[first, last)
    u32 first = usable ? (entry->base + PAGE - 1) / PAGE : entry->base / PAGE;
    u32 last = usable ? end / PAGE : (end + PAGE - 1) / PAGE;
    for (u32 i = first; i < last; ++i)
        if (i * PAGE >= (u32)__kernel_end)
            available[i] = usable;
}

// 将可用页的页号压栈，保留区和内核占用的页不参与分配
void frame_init(void)
{
    u32 count = *(volatile u32 *)0x5000; 
    const struct e820 *map = (const void *)0x5004;
    for (u32 i = 0; i < count; ++i)
        if (map[i].type == 1)
            mark_e820_range(&map[i], 1);
    for (u32 i = 0; i < count; ++i)
        if (map[i].type != 1)
            mark_e820_range(&map[i], 0);
    for (u32 i = 0; i < FRAME_COUNT; ++i)
        if (available[i])
            free_stack[free_pages++] = i;
}

// 取栈顶页号，换算成物理地址
void *frame_alloc(void)
{
    if (!free_pages)
        return 0;
    return (void *)((u32)free_stack[--free_pages] * PAGE);
}

// 将归还的物理页号压回栈顶
void frame_free(void *address)
{
    free_stack[free_pages++] = (u32)address / PAGE;
}

// 取当前空闲物理页数
u32 frame_free_pages(void)
{
    return free_pages;
}
