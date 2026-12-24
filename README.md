# OS/32

为 VMware Workstation 编写的教学内核。目标为单核 32 位 x86、传统 BIOS、主 IDE 通道主盘和 VGA 文本终端。内核及用户程序用 NASM 和 freestanding C 编写，Windows 制盘脚本使用 PowerShell 和 DiskPart。

## 启动与进程

1. BIOS 从 LBA 0 执行 MBR。MBR 保存 BIOS 启动盘号，通过 INT 13h 扩展读入二阶段 loader。
2. Loader 获取 E820 内存图，经 BIOS 把内核暂存到低端内存，开启 A20，装入 GDT 并进入保护模式，将内核复制到物理地址 `0x100000` 后跳转。
3. 内核清零 BSS，初始化 IDT、TSS、8259 PIC、PIT 和二级分页，建立 PID 0 的空闲进程。随后通过 ATA PIO 挂载文件系统，读取 `/etc/inittab` 第一行的绝对路径，加载 PID 1。
4. `init` 启动 Ring 3 的 `/bin/sh`、回收孤儿进程，并在 shell 退出后重启 shell。shell 通过自实现的 `int 0x80` 系统调用加载磁盘中的用户程序。

PCB 表最多容纳 24 个进程，含 PID 0 和 PID 1。每个进程持有保存的中断现场、内核栈、页目录、工作目录、父 PID、等待条件和资源分配。就绪进程按 FIFO 入队，PIT 以约 100 Hz 触发 IRQ0，每 5 个 tick 执行一次 RR 抢占。阻塞、退出和主动让出也进入调度器。调度切换 CR3 和 TSS.ESP0，由 `iretd` 恢复下一进程。退出后回收页表与资源，退出状态保留至父进程调用 `wait`。

PS/2 键盘经 IRQ1 向 shell 提供字符。IDT 支持 CPU 异常、PIC IRQ 和 DPL 3 的系统调用入口。保护模式使用基址为零的平坦代码和数据描述符，地址空间隔离由分页完成。

## 虚拟内存

每个进程使用独立的 1024 项页目录和按需分配的二级页表，页大小 4 KiB。内核在各地址空间中共享低端 64 MiB 的 supervisor 恒等映射。地址转换由进程的页目录和页表完成。每个 PCB 的驻留页数组以虚拟页地址记录最近使用时间和交换槽，物理地址从该进程的 PTE 取得。

用户映像固定在 `0x40000000`，栈位于 `0xc0000000` 下方 16 页，堆由系统调用扩张 8 MiB。加载程序时只调入参数所在栈页，代码、BSS 和堆由访问触发请求分页。缺页异常经地址和权限检查后从可执行文件调入程序页，为 BSS、堆和栈分配零页，或从磁盘交换区读回。代码和只读数据页设为用户只读。定时采样 PTE 的访问位，按采样时间近似 LRU 淘汰本进程的页面。干净页可从映像或零页重建，脏页写入交换区。访问位采样粒度为一个时钟 tick，同一采样区间内的先后顺序无法分辨。

### 伙伴系统

`kernel/buddy.c` 自实现物理内存伙伴分配器。根据 E820 把内核末尾至 64 MiB 内的完整可用页加入空闲链表，排除固件保留区与内核占用区。阶数 0–14 对应 `4 KiB × 2^order` 的连续、自然对齐物理块，各阶使用双向空闲链表。申请时找到最小可用阶并逐级拆分，释放时用 `页号 XOR (1 << order)` 定位伙伴，合并同阶空闲块。块元数据保存阶数和空闲链表链接。

`buddy_alloc(order)` 返回物理块地址，耗尽时返回空指针；`buddy_free(block, order)` 用原始阶数释放。页目录、二级页表与用户页均通过该分配器申请和归还，换出的物理页可以直接用于本进程下一次调入。进程退出同时释放驻留页、交换槽和分页结构。当前分页调用使用阶数 0，分配器接口支持连续多页块。

### 抖动预防

- 局部置换隔离进程的驻留集。达到配额后从本进程选取 LRU 牺牲页，避免一个进程反复换出其他进程正在使用的页面。
- 驻留配额初始为 32 页，下限 16 页，上限 128 页。重复缺页每累计 8 次尝试增加 16 页配额。首次访问页面产生的必然缺页单独处理，干净页换出后以软件 PTE 标志记录历史，以便识别重复缺页。
- 按进程获得的 CPU 时钟计量 32 tick 窗口。窗口内重复缺页不超过 1 次时归还最多 16 页未使用配额，保留已驻留页面。睡眠和等待期间停止计量，时钟中断中只调整配额与采样访问位。
- 全局驻留配额预算为最多 1024 页，并根据实际可用物理页扣除内核分页结构预留后缩减。创建进程前先预留初始配额，预算不足则创建失败，退出归还配额，控制新进程带来的内存负荷。配额总和始终受预算约束。

`ps` 输出 `PAGES/LIMIT` 与当前窗口的 `REFAULTS`，用于观察驻留页数、动态配额及重复缺页。大于单进程配额上限的工作集仍会发生持续换页，实际缺页频率取决于程序访问模式。

## 同步与死锁

- 计数信号量按阻塞顺序直接向等待进程移交许可。共享整数由系统调用读写。生产者与消费者用两个信号量同步单槽缓冲，读者与写者用读者计数与资源锁协调。
- 顺序互斥锁要求进程按锁 ID 递增获取，预防循环等待。
- 检测型互斥锁在进入等待前沿持有者关系检查环，发现环时终止发起本次请求的进程，退出码为 125，并释放该进程持有的锁。
- 银行家算法管理总量为 `(3,3,2)` 的三类可重用资源。进程声明最大需求后申请资源，内核试分配并检查是否存在安全序列，拒绝时回滚并返回 `AGAIN`。显式释放或进程退出归还资源。

死锁恢复的范围是检测型互斥锁的等待图。普通信号量由应用协议管理计数，顺序锁、检测锁和银行家资源各自管理其资源关系。

## 磁盘和二进制格式

磁盘为 32 MiB，每扇区 512 字节。所有格式字段均为小端。

| 区域 | LBA | 内容 |
| --- | --- | --- |
| MBR | 0 | 引导代码、活动的自定义 `0x7f` 分区、`55 aa` |
| Loader | 1–8 | 4 KiB 二阶段引导 |
| 内核 | 9 起 | 链接到 `0x100000` 的平坦映像，扇区对齐 |
| 文件系统超级块 | 2048 | `OFS1`、版本、inode 数、数据区偏移、每文件扇区数、交换区起始扇区和槽数，依次为七个 `u32` |
| inode 表 | 2049–2064 | 128 个 64 字节表项，编号从 0 开始 |
| 文件数据 | `2065 + 32 × inode` | 每个 inode 的固定 32 扇区数据区，文件最大 16 KiB |
| 交换区 | 10240–43007 | 4096 个 4 KiB 交换槽 |

inode 由四个 `u32`（类型、父 inode、字节数、保留）和 48 字节 NUL 结尾文件名组成。类型 0 为空闲、1 为文件、2 为目录。inode 1 是根。路径支持绝对路径、相对路径、`.` 和 `..`。文件系统提供创建、读写、列目录、切换目录和删除。目录必须为空且未被进程用作当前目录才能删除。执行中的映像文件锁定写入和删除。元数据同步写入，文件系统采用固定区段和非日志格式。

`OEX1` 用户程序头为 32 字节，依次是 8 个 `u32`。前五项为 magic、入口虚拟地址、文件负载大小、内存映像大小、页对齐的只读区大小，其余保留。负载从偏移 32 开始，加载基址固定为 `0x40000000`，负载结束至内存映像末尾按零填充。

## 后续构建和 VMware 运行

准备 NASM、`i686-elf-gcc`、`i686-elf-ld`、`i686-elf-objcopy`、`i686-elf-nm`。以下命令从项目根目录执行，DiskPart 步骤使用管理员 PowerShell。

```powershell
.\tools\Build.ps1
.\tools\New-VmDisk.ps1
.\tools\Install-Image.ps1
```

`Build.ps1 -ToolPrefix i386-elf-` 可以切换工具链前缀。制盘脚本创建固定大小的 `build/os.vhd`，安装脚本先写 VHD 数据区，再导出 `build/os.vmdk` 与 `build/os-flat.vmdk`。VMware 以描述文件 `os.vmdk` 打开虚拟盘，保留两个 VMDK 文件在同一目录中。

构建脚本还支持 `-Clang`，以 `--target=i386-unknown-none-elf` 生成 32 位 ELF 目标文件，并通过 `-Linker`、`-Objcopy` 和 `-Nm` 指定各工具路径。`-SelfTest` 会编入启动时的伙伴系统检查，耗尽空闲页并校验页间独立性、交错释放后的大块合并与空闲页计数。

在 VMware Workstation 创建 Other 32-bit 客户机，配置 1 个虚拟 CPU、64 MiB 内存、传统 BIOS，并把已有的 `build/os.vmdk` 挂到 IDE 0:0，设为启动盘。客户机内的文件修改保存在 VMware 使用的 VMDK 中。

`tools/os.vmx` 提供上述配置，并配置 COM1 为服务器端命名管道 `\\.\pipe\os32`。将它复制到 `build/os.vmx` 后可以直接打开。串口与 VGA 共用命令行，串口输入通过 IRQ4 进入字符队列。

### 本机复现命令

2026-11-18 已用本机 Clang 17.0.6、GNU ELF ld 2.41、GNU objcopy/nm 2.40 和 NASM 2.16.03 完成交叉编译。下载到项目目录的 NASM 与 ELF 链接器分别位于 `build/toolchain/nasm/nasm-2.16.03/` 和 `build/toolchain/bin/`。

```powershell
$clangPath = 'D:/Software/MATLABR2024b/toolbox/sldrt/clang/win64/clang.exe'
$ldPath = Join-Path $PWD 'build/toolchain/bin/i686-elf-ld.exe'
$nasmPath = Join-Path $PWD 'build/toolchain/nasm/nasm-2.16.03/nasm.exe'
$vmrunPath = 'D:/Software/VMware/VMware workstation/vmrun.exe'

.\tools\Build.ps1 -SelfTest -Clang $clangPath -Linker $ldPath -Nasm $nasmPath -Objcopy (Get-Command objcopy).Source -Nm (Get-Command nm).Source
# 首次创建磁盘时执行
.\tools\New-VmDisk.ps1
.\tools\Install-Image.ps1
Copy-Item tools/os.vmx build/os.vmx
.\tools\Verify-Vmware.ps1 -Vmrun $vmrunPath
```

已有磁盘需要先关闭虚拟机，再运行 `Install-Image.ps1 -Replace` 安装新构建。该参数会把 VMDK 的文件系统恢复为源码中的初始内容。验证脚本启动虚拟机，通过 COM1 执行用户命令，并将完整输出保存为 `build/verification.log`。脚本要求使用 `-SelfTest` 构建，以及安装含串口配置的 `os.vmx`，测试目录 `/verify` 和文件 `/persist` 用于验证并在成功后删除。验证结束后虚拟机停在 shell。

## 命令行验证

| 命令 | 预期结果 |
| --- | --- |
| `ps` | 显示 PID 0、PID 1、shell 及其父子关系、状态、驻留页/配额和重复缺页数 |
| `run proctest` | 创建并阻塞子进程、唤醒、等待状态、终止，并验证两个持续执行的进程能由 PIT 抢占轮转 |
| `run proctest park &`，随后 `ps`、`wake PID`、`wait PID` | shell 显示子进程为 park，唤醒后回收退出状态 23 |
| `run syncdemo` | 生产者/消费者、读者/写者各输出 PASS |
| `run deadlock` | 验证银行家拒绝不安全请求、顺序锁规则和发现环后的恢复 |
| `run vmtest` | 写入 192 页并逆序读取，验证零填充及换入数据 |
| `mkdir /demo`、`cd /demo`、`append note hello`、`cat note` | 建立树型目录、写文件并输出 `hello` |

在 `user/` 新建一个 C 文件，每个文件对应一个独立程序。入口为 `int main(const char *arg)`，`arg` 是命令名后的单个字符串。

```c
#include "os.h"

int main(const char *arg)
{
    u_puts("pid ");
    u_number(u_pid());
    u_puts(" says: ");
    u_puts(arg);
    u_puts("\n");
    return 0;
}
```

例如将其保存为 `user/hello.c`，重新构建并安装一份磁盘后执行 `run hello world`。系统调用号与共享结构见 `include/abi.h`，用户态 C 封装见 `user/os.h`。

### 已执行的 VMware 验证

2026-11-18 在 VMware Workstation 17 的 BIOS、64 MiB、单 CPU、IDE 0:0 配置下通过以下检查，完整记录见 `build/verification.log`。

| 检查 | 实际结果 |
| --- | --- |
| ELF 与链接 | ELF32、Intel 80386、内核入口 `0x100000`，最终构建无编译和链接告警 |
| 启动 | MBR → loader → 内核 → PID 0/PID 1 → shell |
| 伙伴系统 | 拆分、全页耗尽、页间独立、交错释放合并及空闲计数恢复均通过 |
| 进程管理 | `proctest PASS`，覆盖创建、阻塞、唤醒、终止、退出、wait 与 RR 抢占 |
| 同步与死锁 | 生产者/消费者、读者/写者、银行家算法、锁顺序与检测恢复均通过 |
| 请求分页与 PFF | 192 页写入和逆序校验通过，观察到驻留页/配额为 `128/128`，配额从初始 32 页增长 |
| 退出回收 | 连续两次运行 `vmtest` 成功，退出后 PCB 列表恢复到 idle、init 和 shell |
| 文件系统 | 建目录、相对路径、读写、列目录、删除成功，重启后读回 `reboot-ok` |

自动化命令由 COM1 输入，屏幕引导另通过 VMware 控制台观察确认。PS/2 键盘的交互操作尚需单独手动检查。

参考手册见 [Intel IA-32 系统编程手册](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html)、[DiskPart create vdisk](https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-server-2012-r2-and-2012/gg252579%28v%3Dws.11%29)、[Microsoft 固定 VHD 格式说明](https://learn.microsoft.com/en-us/archive/msdn-magazine/2009/april/windows-with-c-the-virtual-disk-api-in-windows-7)和 [VMware 虚拟磁盘类型](https://developer.broadcom.com/xapis/virtual-disk-api/latest/vddkDataStruct.5.3.html)。
