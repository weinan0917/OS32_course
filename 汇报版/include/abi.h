#ifndef ABI_H
#define ABI_H

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int i32;
typedef unsigned long long u64;

#define USER_BASE 0x40000000u
#define USER_TOP  0xc0000000u
#define ARG_MAX 128
#define PATH_MAX 192
#define NAME_MAX 47
#define PROC_MAX 24
#define WAIT_ANY (-1)

// 系统调用号
enum {
    SYS_EXIT,  // 退出进程
    SYS_WRITE,  // 写终端
    SYS_SPAWN,  // 创建子进程
    SYS_WAIT,  // 等待子进程退出
    SYS_YIELD,  // 让权CPU
    SYS_SLEEP,  // 睡眠
    SYS_PID,  // 取当前进程号
    SYS_PS,  // 获取进程列表
    SYS_KILL,  // 终止指定进程
    SYS_PARK,  // 阻塞直到被唤醒
    SYS_STOP,  // 停止目标进程
    SYS_WAKE,  // 唤醒指定进程
    SYS_TICKS,  // 读系统时钟数
    SYS_GROW,  // 增加常驻页
    SYS_FS_STAT,  // 取文件或目录信息
    SYS_FS_READ,  // 读文件
    SYS_FS_WRITE,  // 写文件
    SYS_FS_CREATE,  // 创建文件
    SYS_FS_REMOVE,  // 删除文件
    SYS_FS_LIST,  // 列出目录内容
    SYS_CD,  // 切换当前目录
    SYS_PWD,  // 取当前目录
    SYS_SYNC_NEW,  // 创建同步对象
    SYS_SYNC_WAIT,   // 在同步对象上等待
    SYS_SYNC_POST,  // 向同步对象传递信号
    SYS_SYNC_CLOSE,  // 关闭同步对象
    SYS_SHARE_NEW,  // 创建共享内存块
    SYS_SHARE_GET,  // 获取共享块信息
    SYS_SHARE_SET,  // 写共享块
    SYS_SHARE_CLOSE,  // 关共享块
    SYS_CLAIM,   // 占用某资源
    SYS_REQUEST,  // 请求某资源
    SYS_RELEASE  // 释放某资源
};
// 进程状态有 FREE空闲、 READY就绪、 RUNNING运行、 BLOCKED阻塞、 ZOMBIE已退
enum { P_FREE, P_READY, P_RUNNING, P_BLOCKED, P_ZOMBIE };
// 阻塞原因有 NONE未阻塞、 SLEEP睡、 CHILD等子进程、 SYNC等同步 、PARK挂起
enum { W_NONE, W_SLEEP, W_CHILD, W_SYNC, W_PARK };
// 同步对象有信号量、有序等待、死锁检测
enum { SYNC_SEM, SYNC_ORDERED, SYNC_DETECT };
// 文件系统类型有普通文件、目录
enum { FS_FILE = 1, FS_DIR = 2 };
enum { ERR = -1, AGAIN = -2, BUSY = -3 };
enum { DEADLOCK_EXIT = 125 };

struct proc_info {
    i32 pid, parent, state, reason;
    char name[NAME_MAX + 1];
    u32 resident_pages;
};
struct file_info {
    u32 type, size;
    char name[NAME_MAX + 1];
};
// wait成功后同时带回子进程号和退出码
struct wait_info {
    i32 pid, status;
};

#endif
