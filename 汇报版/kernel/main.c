#include "kernel.h"

// 初始化内核，读系统初始化表并创建1号进程
void kmain(void)
{
    char init[PATH_MAX];
    struct file_info info;
    serial_init();  // 初始化串口
    console_write("OS/32 boot\n");
    arch_init();  // 初始化描述符表、中断控制器和时钟
    vm_init();  // 开启分页
    proc_init();  // 建立0号进程idle
    fs_init();  // 读i节点表
    // 从根目录查找/etc/inittab作为init的绝对路径
    u32 table = fs_lookup(1, "/etc/inittab");
    if (fs_stat(table, &info) < 0 || !info.size || info.size >= sizeof(init) ||
        fs_read(table, 0, init, info.size) != (int)info.size)
        panic("cannot read /etc/inittab");
    init[info.size] = 0;  // 补结束符
    for (u32 i = 0; i < info.size; ++i) {
        if (init[i] == '\r' || init[i] == '\n') {
            init[i] = 0;
            break;
        }
    }
    // init由0号进程创建，进程号应为1
    if (*init != '/' || proc_spawn(current, init, "") != 1)
        panic("cannot start init");

    proc_start();  // 首次调度，转入init执行
}
