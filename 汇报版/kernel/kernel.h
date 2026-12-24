#ifndef KERNEL_H
#define KERNEL_H

#include "abi.h"
#include "disk.h"

#define PAGE 4096u  // 每页4096字节
#define IDENTITY_MB 64  // 内核恒等映射范围为低64MB，0号页除外
#define KSTACK_SIZE 8192u  // 每个进程的内核栈占8KB
#define USER_STACK (USER_TOP - 16 * PAGE)  // 用户栈下界，栈区共16页
#define HEAP_LIMIT (8 * 1024 * 1024u)  // 堆最多扩展8MB
#define LRU_PAGES 128u  // 每个进程记录128个待置换页

// 驻留页表项，物理页号从本进程的二级页表中取
struct resident_page {
    u32 address;  // 虚拟页起始地址
    u64 used;  // 最近一次访问的时间戳
};

// 中断栈帧，按栈内地址从低到高排列
struct trap {
    u32 gs, fs, es, ds;
    u32 edi, esi, ebp, saved_esp, ebx, edx, ecx, eax;  // saved_esp由pushad压入，popad跳过
    u32 vector, error, eip, cs, eflags, esp, ss;  // 跨特权级时才压入esp和ss
};

// 进程控制块PCB
struct process {
    i32 pid, parent, state, reason, status;  // 进程号、父进程号、进程状态、阻塞原因、退出码
    u32 wait_value;  // 等待的子进程号或同步对象编号
    u32 deadline;  // 睡眠到期的时钟数
    u64 wait_order;  // 阻塞序号，越小表示越先等待
    struct process *next;  // 就绪队列中下一进程的PCB地址
    struct trap *frame;  // 内核栈中保存的中断现场
    u32 *directory;  // 进程页目录基址
    u32 cwd, executable;  // 工作目录和可执行文件的i节点号
    u32 image_bytes, image_end;  // 映像的文件字节数和内存结束地址，后者包含BSS并按页对齐
    u32 text_end, heap_end;  // 只读区上界和堆顶，均不含边界地址
    u32 max_claim[3], allocation[3];  // 三类资源的最大需求量和已分配量
    struct resident_page pages[LRU_PAGES];  // 进程驻留集中的置换候选页
    u32 tracked, resident_count;  // 候选页数、实际驻留页数
    char name[NAME_MAX + 1];
};

extern struct process processes[PROC_MAX], *current;
extern u32 ticks;

void *memset(void *, int, u32);
void *memcpy(void *, const void *, u32);
u32 strlen(const char *);
int strcmp(const char *, const char *);
void console_put(char);
void console_write(const char *);
void console_number(u32);
void panic(const char *) __attribute__((noreturn));
void arch_init(void);
void arch_switch(u32 *directory, u32 stack);
void trap_resume(struct trap *) __attribute__((noreturn));
struct trap *trap_dispatch(struct trap *);
void irq_ack(u32 vector);
void serial_init(void);
int disk_read(u32 lba, void *sector);
int disk_write(u32 lba, const void *sector);

static inline void outb(u16 port, u8 value)
{
    __asm__ volatile ("outb %0,%1" :: "a"(value), "Nd"(port));
}

static inline u8 inb(u16 port)
{
    u8 value;
    __asm__ volatile ("inb %1,%0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void invalidate(u32 address)
{
    __asm__ volatile ("invlpg (%0)" :: "r"(address) : "memory");
}

void fs_init(void);
// 从cwd查找path，返回i节点号
u32 fs_lookup(u32 cwd, const char *path);
int fs_stat(u32 id, struct file_info *);
int fs_read(u32 id, u32 off, void *data, u32 length);
int fs_write(u32 id, u32 off, const void *data, u32 length);
int fs_create(u32 cwd, const char *, u32 type);
int fs_remove(u32 id);
int fs_list(u32 id, u32 *cursor, struct file_info *);
int fs_path(u32 id, char out[PATH_MAX]);

void frame_init(void);
void *frame_alloc(void);
void frame_free(void *address);
u32 frame_free_pages(void);

void vm_init(void);
u32 *vm_kernel_directory(void);
u32 *vm_create(void);
void vm_destroy(struct process *);
void vm_sample(void);
int vm_fault(struct process *, u32 address, int write);
int vm_copy_from(struct process *, void *out, u32 src, u32 count);
int vm_copy_to(struct process *, u32 dst, const void *in, u32 count);
int vm_string(struct process *, char *out, u32 src, u32 limit);

void proc_init(void);
struct process *proc_find(i32 pid);
int proc_spawn(struct process *parent, const char *path, const char *arg);
void proc_exit(struct process *, i32 status);
void proc_block(u32 reason, u32 value);
void proc_stop(struct process *, u32 reason, u32 value);
void proc_ready(struct process *);
int proc_clock(void);
int proc_wait(i32 pid, u32 result);
struct trap *proc_schedule(int rotate);
void proc_start(void) __attribute__((noreturn));

int sync_new(u32 mode, u32 value);
int sync_wait(i32 id);
int sync_post(i32 id);
int sync_close(i32 id);
int share_new(i32 value);
int share_get(i32 id, i32 *value);
int share_set(i32 id, i32 value);
int share_close(i32 id);
void sync_exit(struct process *);
int banker_claim(const u32 *);
int banker_request(const u32 *);
int banker_release(const u32 *);

int syscall(struct trap *);

#endif
