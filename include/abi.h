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

enum {
    SYS_EXIT, SYS_WRITE, SYS_GETCH, SYS_SPAWN, SYS_WAIT, SYS_YIELD,
    SYS_SLEEP, SYS_PID, SYS_PS, SYS_KILL, SYS_PARK, SYS_STOP, SYS_WAKE,
    SYS_TICKS, SYS_GROW, SYS_FS_STAT, SYS_FS_READ, SYS_FS_WRITE,
    SYS_FS_CREATE, SYS_FS_REMOVE, SYS_FS_LIST, SYS_CD, SYS_PWD,
    SYS_SYNC_NEW, SYS_SYNC_WAIT, SYS_SYNC_POST, SYS_SYNC_CLOSE,
    SYS_SHARE_NEW, SYS_SHARE_GET, SYS_SHARE_SET, SYS_SHARE_CLOSE,
    SYS_CLAIM, SYS_REQUEST, SYS_RELEASE
};

enum { P_FREE, P_READY, P_RUNNING, P_BLOCKED, P_ZOMBIE };
enum { W_NONE, W_SLEEP, W_CHILD, W_KEY, W_SYNC, W_PARK };
enum { SYNC_SEM, SYNC_ORDERED, SYNC_DETECT };
enum { FS_FILE = 1, FS_DIR = 2 };
enum { ERR = -1, AGAIN = -2, BUSY = -3 };
enum { DEADLOCK_EXIT = 125 };

struct proc_info {
    i32 pid, parent, state, reason;
    char name[NAME_MAX + 1];
    u32 resident_pages, resident_limit, refaults;
};

struct file_info {
    u32 type, size;
    char name[NAME_MAX + 1];
};

struct wait_info {
    i32 pid, status;
};

#endif
