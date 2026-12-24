#include "os.h"

#define PAGE_BYTES 4096u
#define TEST_PAGES 192u

static volatile u32 bss_probe[1024];

int main(const char *arg)
{
    volatile u32 *memory = u_grow(TEST_PAGES * PAGE_BYTES);
    if (!memory || bss_probe[1023])
        return 1;
    for (u32 i = 0; i < TEST_PAGES; ++i) {
        u32 offset = i * PAGE_BYTES / sizeof(u32);
        if (memory[offset]) {
            u_puts("vmtest FAIL: zero fill\n");
            return 1;
        }
        memory[offset] = 0x20534000u + i;
        memory[offset + 1023] = ~i;
    }
    for (u32 n = TEST_PAGES; n > 0; --n) {
        u32 i = n - 1, offset = i * PAGE_BYTES / sizeof(u32);
        if (memory[offset] != 0x20534000u + i || memory[offset + 1023] != ~i) {
            u_puts("vmtest FAIL: swap contents\n");
            return 1;
        }
    }
    for (u32 slot = 1; slot < PROC_MAX; ++slot) {
        struct proc_info info;
        if (u_ps(slot, &info) < 0 || info.pid != u_pid())
            continue;
        if (info.resident_pages > info.resident_limit || info.resident_limit > 128 ||
            info.resident_limit < 16)
            return 1;
        u_puts("vmtest resident pages/limit ");
        u_number(info.resident_pages);
        u_puts("/");
        u_number(info.resident_limit);
        u_puts(", refaults ");
        u_number(info.refaults);
        u_puts("\n");
        break;
    }
    u_puts("vmtest PASS: 192 demand-paged pages and swap data\n");
    return 0;
}
