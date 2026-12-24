#ifndef KERNEL_H
#define KERNEL_H

#include "abi.h"
#include "disk.h"

#define PAGE 4096u
#define IDENTITY_MB 64
#define KSTACK_SIZE 8192u
#define USER_STACK (USER_TOP - 16 * PAGE)
#define HEAP_LIMIT (8 * 1024 * 1024u)
#define BUDDY_MAX_ORDER 14u
#define VM_MAX_RESIDENT 128u

/* Entries are grouped by process and keyed by virtual page address. */
struct resident_page {
    u32 address, swap_slot;
    u64 used;
};

struct trap {
    u32 gs, fs, es, ds;
    u32 edi, esi, ebp, saved_esp, ebx, edx, ecx, eax;
    u32 vector, error, eip, cs, eflags, esp, ss;
};

struct process {
    i32 pid, parent, state, reason, status;
    u32 wait_value, deadline;
    u64 wait_order;
    struct process *next;
    struct trap *frame;
    u32 *directory;
    u32 cwd, executable, image_bytes, image_end, text_end, heap_end;
    u32 max_claim[3], allocation[3];
    struct resident_page pages[VM_MAX_RESIDENT];
    u32 resident_count, resident_limit, refaults, sample_ticks;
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
void keyboard_irq(void);
int keyboard_get(void);
void serial_init(void);
void serial_irq(void);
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
u32 fs_lookup(u32 cwd, const char *path);
int fs_stat(u32 id, struct file_info *);
int fs_read(u32 id, u32 off, void *data, u32 length);
int fs_write(u32 id, u32 off, const void *data, u32 length);
int fs_create(u32 cwd, const char *, u32 type);
int fs_remove(u32 id);
int fs_list(u32 id, u32 *cursor, struct file_info *);
int fs_path(u32 id, char out[PATH_MAX]);

void buddy_init(void);
void *buddy_alloc(u32 order);
void buddy_free(void *block, u32 order);
u32 buddy_free_pages(void);

void vm_init(void);
u32 *vm_kernel_directory(void);
u32 *vm_create(struct process *);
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
void proc_wake(u32 reason, u32 value);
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
