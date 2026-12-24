#ifndef DISK_H
#define DISK_H

#include "abi.h"

#define SECTOR_SIZE 512u
#define FS_LBA 2048u
#define FS_MAGIC 0x3153464fu
#define FS_INODES 128u
#define FS_INODE_SECTORS 16u
#define FS_FILE_SECTORS 32u
#define FS_FILE_MAX (FS_FILE_SECTORS * SECTOR_SIZE)
#define FS_DATA_START (1u + FS_INODE_SECTORS)
#define SWAP_LBA (FS_LBA + 8192u)
#define SWAP_SLOTS 4096u
#define EXEC_MAGIC 0x3158454fu
#define EXEC_HEADER_SIZE 32u

struct fs_super {
    u32 magic, version, inodes, data_start, file_sectors, swap_start, swap_slots;
};

struct fs_inode {
    u32 type, parent, size, reserved;
    char name[48];
};

struct exec_header {
    u32 magic, entry, file_size, mem_size, text_size, reserved[3];
};

_Static_assert(sizeof(struct exec_header) == EXEC_HEADER_SIZE, "executable header layout");
_Static_assert(sizeof(struct fs_inode) == 64, "inode layout");
_Static_assert(FS_INODES * sizeof(struct fs_inode) == FS_INODE_SECTORS * SECTOR_SIZE,
               "inode table size");

#endif
