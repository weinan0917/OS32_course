#include "kernel.h"

void kmain(void)
{
    char init[PATH_MAX];
    struct file_info info;
    serial_init();
    console_write("OS/32 boot\n");
    arch_init();
    vm_init();
#ifdef OS_SELFTEST
    extern void memory_selftest(void);
    memory_selftest();
#endif
    proc_init();
    fs_init();
    u32 table = fs_lookup(1, "/etc/inittab");
    if (fs_stat(table, &info) < 0 || !info.size || info.size >= sizeof(init) ||
        fs_read(table, 0, init, info.size) != (int)info.size)
        panic("cannot read /etc/inittab");
    init[info.size] = 0;
    for (u32 i = 0; i < info.size; ++i) {
        if (init[i] == '\r' || init[i] == '\n') {
            init[i] = 0;
            break;
        }
    }
    if (*init != '/' || proc_spawn(current, init, "") != 1)
        panic("cannot start init");
    proc_start();
}
