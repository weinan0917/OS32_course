#ifndef USER_OS_H
#define USER_OS_H

#include "abi.h"

// 执行int 0x80，EAX传系统调用号和返回值，EBX、ECX、EDX、ESI依次传4个参数
static inline int os_call(u32 call, u32 a, u32 b, u32 c, u32 d)
{
    // 内核可能通过参数中的用户地址读写内存，故将memory列入修改项
    __asm__ volatile ("int $0x80" : "+a"(call) : "b"(a), "c"(b), "d"(c), "S"(d) : "cc", "memory");
    return call;
}

void u_exit(int status) __attribute__((noreturn));  // 退出进程
int u_wait(int pid, struct wait_info *event);  // 等待子进程，pid为WAIT_ANY时等待任一子进程
int u_join(int pid);  // 取指定子进程的退出码
u32 u_len(const char *s);
int u_equal(const char *a, const char *b);
void u_puts(const char *s);
void u_number(int number);
void u_pack(char *out, const u32 *numbers, u32 count);
int u_unpack(const char *in, u32 *out, u32 count);

// 将p起始的len个字节写到终端
static inline int u_write(const void *p, u32 len)
{
    return os_call(SYS_WRITE, (u32)p, len, 0, 0);
}

// 执行path指定的程序，arg为参数串，成功返回子进程号
static inline int u_spawn(const char *path, const char *arg)
{
    return os_call(SYS_SPAWN, (u32)path, (u32)arg, 0, 0);
}

// 主动让出CPU，当前进程仍可参与调度
static inline void u_yield(void)
{
    os_call(SYS_YIELD, 0, 0, 0, 0);
}

// 睡眠ticks个时钟周期
static inline void u_sleep(u32 ticks)
{
    os_call(SYS_SLEEP, ticks, 0, 0, 0);
}

// 取当前进程号
static inline int u_pid(void)
{
    return os_call(SYS_PID, 0, 0, 0, 0);
}

// 按进程表下标slot取进程信息，slot和进程号不一定相同
static inline int u_ps(u32 slot, struct proc_info *p)
{
    return os_call(SYS_PS, slot, (u32)p, 0, 0);
}

// 终止指定进程，退出码为137
static inline int u_kill(int pid)
{
    return os_call(SYS_KILL, pid, 0, 0, 0);
}

// 挂起指定的就绪或运行进程
static inline int u_stop(int pid)
{
    return os_call(SYS_STOP, pid, 0, 0, 0);
}

// 唤醒由stop或park挂起的进程
static inline int u_wake(int pid)
{
    return os_call(SYS_WAKE, pid, 0, 0, 0);
}

// 挂起当前进程，等待其他进程调用wake
static inline int u_park(void)
{
    return os_call(SYS_PARK, 0, 0, 0, 0);
}

// 取系统启动以来的时钟计数
static inline u32 u_ticks(void)
{
    return os_call(SYS_TICKS, 0, 0, 0, 0);
}

// 将堆扩大size字节，返回原堆顶，首次访问时分配物理页
static inline void *u_grow(u32 size)
{
    return (void *)os_call(SYS_GROW, size, 0, 0, 0);
}

// 取文件或目录信息存入f
static inline int u_stat(const char *path, struct file_info *f)
{
    return os_call(SYS_FS_STAT, (u32)path, (u32)f, 0, 0);
}

// 从文件偏移off处读len个字节到p，返回实际读入字节数
static inline int u_read(const char *path, u32 off, void *p, u32 len)
{
    return os_call(SYS_FS_READ, (u32)path, off, (u32)p, len);
}

// 将p起始的len个字节写到文件偏移off处，返回实际写入字节数
static inline int u_writefile(const char *path, u32 off, const void *p, u32 len)
{
    return os_call(SYS_FS_WRITE, (u32)path, off, (u32)p, len);
}

// 按type创建普通文件或目录
static inline int u_create(const char *path, u32 type)
{
    return os_call(SYS_FS_CREATE, (u32)path, type, 0, 0);
}

// 删除普通文件或空目录
static inline int u_remove(const char *path)
{
    return os_call(SYS_FS_REMOVE, (u32)path, 0, 0, 0);
}

// 取一项目录信息，cursor初值为0，成功后指向下次查找的i节点
static inline int u_list(const char *path, u32 *cursor, struct file_info *f)
{
    return os_call(SYS_FS_LIST, (u32)path, *cursor, (u32)f, (u32)cursor);
}

// 切换当前进程的工作目录
static inline int u_cd(const char *path)
{
    return os_call(SYS_CD, (u32)path, 0, 0, 0);
}

// 取当前目录的绝对路径，len包括结束符所占空间
static inline int u_pwd(char *path, u32 len)
{
    return os_call(SYS_PWD, (u32)path, len, 0, 0);
}

// 创建初值为value的信号量或互斥锁，返回对象编号
static inline int u_sem(u32 mode, u32 value)
{
    return os_call(SYS_SYNC_NEW, mode, value, 0, 0);
}

// P操作，取不到许可时阻塞，唤醒成功后已获得许可
static inline int u_down(int id)
{
    return os_call(SYS_SYNC_WAIT, id, 0, 0, 0);
}

// V操作，有等待进程时直接交给最先阻塞的进程，否则计数加1
static inline int u_up(int id)
{
    return os_call(SYS_SYNC_POST, id, 0, 0, 0);
}

// 关闭当前进程创建的同步对象
static inline int u_semclose(int id)
{
    return os_call(SYS_SYNC_CLOSE, id, 0, 0, 0);
}

// 创建初值为value的共享整数，返回编号
static inline int u_share(int value)
{
    return os_call(SYS_SHARE_NEW, value, 0, 0, 0);
}

// 取共享整数的值存入p所指的地址
static inline int u_get(int id, int *p)
{
    return os_call(SYS_SHARE_GET, id, (u32)p, 0, 0);
}

// 修改共享整数的值
static inline int u_set(int id, int value)
{
    return os_call(SYS_SHARE_SET, id, value, 0, 0);
}

// 释放当前进程创建的共享整数
static inline int u_shareclose(int id)
{
    return os_call(SYS_SHARE_CLOSE, id, 0, 0, 0);
}

// 声明三类资源的最大需求量，p指向含3个元素的数组
static inline int u_claim(const u32 *p)
{
    return os_call(SYS_CLAIM, (u32)p, 0, 0, 0);
}

// 申请p中指定的资源量，暂时无法分配时返回AGAIN
static inline int u_request(const u32 *p)
{
    return os_call(SYS_REQUEST, (u32)p, 0, 0, 0);
}

// 归还p中指定的资源量
static inline int u_release(const u32 *p)
{
    return os_call(SYS_RELEASE, (u32)p, 0, 0, 0);
}


#endif
