#ifndef USER_OS_H
#define USER_OS_H

#include "abi.h"

static inline int os_call(u32 call, u32 a, u32 b, u32 c, u32 d)
{
    __asm__ volatile ("int $0x80" : "+a"(call) : "b"(a), "c"(b), "d"(c), "S"(d) : "cc", "memory");
    return call;
}

void u_exit(int status) __attribute__((noreturn));
int u_wait(int pid, struct wait_info *event);
int u_join(int pid);
int u_getch(void);
u32 u_len(const char *s);
int u_equal(const char *a, const char *b);
void u_puts(const char *s);
void u_number(int number);
void u_pack(char *out, const u32 *numbers, u32 count);
int u_unpack(const char *in, u32 *out, u32 count);

static inline int u_write(const void *p, u32 len) { return os_call(SYS_WRITE, (u32)p, len, 0, 0); }
static inline int u_spawn(const char *path, const char *arg) { return os_call(SYS_SPAWN, (u32)path, (u32)arg, 0, 0); }
static inline void u_yield(void) { os_call(SYS_YIELD, 0, 0, 0, 0); }
static inline void u_sleep(u32 ticks) { os_call(SYS_SLEEP, ticks, 0, 0, 0); }
static inline int u_pid(void) { return os_call(SYS_PID, 0, 0, 0, 0); }
static inline int u_ps(u32 slot, struct proc_info *p) { return os_call(SYS_PS, slot, (u32)p, 0, 0); }
static inline int u_kill(int pid) { return os_call(SYS_KILL, pid, 0, 0, 0); }
static inline int u_stop(int pid) { return os_call(SYS_STOP, pid, 0, 0, 0); }
static inline int u_wake(int pid) { return os_call(SYS_WAKE, pid, 0, 0, 0); }
static inline int u_park(void) { return os_call(SYS_PARK, 0, 0, 0, 0); }
static inline u32 u_ticks(void) { return os_call(SYS_TICKS, 0, 0, 0, 0); }
static inline void *u_grow(u32 size) { return (void *)os_call(SYS_GROW, size, 0, 0, 0); }
static inline int u_stat(const char *path, struct file_info *f) { return os_call(SYS_FS_STAT, (u32)path, (u32)f, 0, 0); }
static inline int u_read(const char *path, u32 off, void *p, u32 len) { return os_call(SYS_FS_READ, (u32)path, off, (u32)p, len); }
static inline int u_writefile(const char *path, u32 off, const void *p, u32 len) { return os_call(SYS_FS_WRITE, (u32)path, off, (u32)p, len); }
static inline int u_create(const char *path, u32 type) { return os_call(SYS_FS_CREATE, (u32)path, type, 0, 0); }
static inline int u_remove(const char *path) { return os_call(SYS_FS_REMOVE, (u32)path, 0, 0, 0); }
static inline int u_list(const char *path, u32 *cursor, struct file_info *f) { return os_call(SYS_FS_LIST, (u32)path, *cursor, (u32)f, (u32)cursor); }
static inline int u_cd(const char *path) { return os_call(SYS_CD, (u32)path, 0, 0, 0); }
static inline int u_pwd(char *path, u32 len) { return os_call(SYS_PWD, (u32)path, len, 0, 0); }
static inline int u_sem(u32 mode, u32 value) { return os_call(SYS_SYNC_NEW, mode, value, 0, 0); }
static inline int u_down(int id) { return os_call(SYS_SYNC_WAIT, id, 0, 0, 0); }
static inline int u_up(int id) { return os_call(SYS_SYNC_POST, id, 0, 0, 0); }
static inline int u_semclose(int id) { return os_call(SYS_SYNC_CLOSE, id, 0, 0, 0); }
static inline int u_share(int value) { return os_call(SYS_SHARE_NEW, value, 0, 0, 0); }
static inline int u_get(int id, int *p) { return os_call(SYS_SHARE_GET, id, (u32)p, 0, 0); }
static inline int u_set(int id, int value) { return os_call(SYS_SHARE_SET, id, value, 0, 0); }
static inline int u_shareclose(int id) { return os_call(SYS_SHARE_CLOSE, id, 0, 0, 0); }
static inline int u_claim(const u32 *p) { return os_call(SYS_CLAIM, (u32)p, 0, 0, 0); }
static inline int u_request(const u32 *p) { return os_call(SYS_REQUEST, (u32)p, 0, 0, 0); }
static inline int u_release(const u32 *p) { return os_call(SYS_RELEASE, (u32)p, 0, 0, 0); }

#endif
