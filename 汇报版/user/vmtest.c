#include "os.h"

#define PAGE_BYTES 4096u  // 每页4096字节
#define TEST_PAGES 192u

static volatile u32 bss_probe[1024];

// 从进程表取自己的驻留页数
static int resident_pages(void)
{
    int pid = u_pid();
    struct proc_info info;
    for (u32 i = 1; i < PROC_MAX; ++i)
        if (u_ps(i, &info) == 0 && info.pid == pid)
            return info.resident_pages;
    return ERR;
}

int main(const char *arg)
{
    if (bss_probe[1023])
        return 1;
    int before = resident_pages();
    volatile u32 *memory = u_grow(TEST_PAGES * PAGE_BYTES);
    if (!memory || before < 0 || resident_pages() != before)
        return 1;

    // 先只读，访问的页数超过候选表容量，前面的干净页会被淘汰
    for (u32 i = 0; i < TEST_PAGES; ++i) {
        if (memory[i * PAGE_BYTES / sizeof(u32)]) {
            u_puts("vmtest FAIL: zero fill\n");
            return 1;
        }
    }
    int clean = resident_pages();
    if (clean <= before || clean >= before + (int)TEST_PAGES)
        return 1;

    // 从头写一遍，已被淘汰的页重新调入后仍应为0
    for (u32 i = 0; i < TEST_PAGES; ++i) {
        u32 offset = i * PAGE_BYTES / sizeof(u32);
        if (memory[offset] || memory[offset + 1023])
            return 1;
        memory[offset] = 0x20534000u + i;
        memory[offset + 1023] = ~i;
    }

    for (u32 n = TEST_PAGES; n > 0; --n) {
        u32 i = n - 1, offset = i * PAGE_BYTES / sizeof(u32);
        if (memory[offset] != 0x20534000u + i || memory[offset + 1023] != ~i) {
            u_puts("vmtest FAIL: page contents\n");
            return 1;
        }
    }

    int written = resident_pages();
    if (written < (int)TEST_PAGES)
        return 1;
    u_puts("vmtest resident pages: before ");
    u_number(before);
    u_puts(", read ");
    u_number(clean);
    u_puts(", written ");
    u_number(written);
    u_puts("\nvmtest PASS: demand paging, clean page LRU, 192 dirty pages\n");
    return 0;
}
