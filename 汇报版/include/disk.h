#ifndef DISK_H
#define DISK_H

#include "abi.h"

#define SECTOR_SIZE 512u  // 磁盘一个扇区 512 字节
#define FS_LBA 2048u  // LBA所在的磁盘逻辑块地址
#define FS_MAGIC 0x3153464fu  
#define FS_INODES 128u  // 文件系统最多支持128个i节点
#define FS_INODE_SECTORS 16u  // i节点表占16个扇区
#define FS_FILE_SECTORS 32u  // 每个文件的最大扇区数为32
#define FS_FILE_MAX (FS_FILE_SECTORS * SECTOR_SIZE)  // 单个文件最大字节数为32×512字节
#define FS_DATA_START (1u + FS_INODE_SECTORS)
#define EXEC_MAGIC 0x3158454fu
#define EXEC_HEADER_SIZE 32u

struct fs_super {
    u32 magic, version, inodes, data_start, file_sectors;
};

// 一个扇区8个i节点
struct fs_inode {
    u32 type, parent, size, reserved;
    char name[48];
};

struct exec_header {
    u32 magic, entry, file_size, mem_size, text_size, reserved[3];
};
// 三条断言
_Static_assert(sizeof(struct exec_header) == EXEC_HEADER_SIZE, "executable header layout");
_Static_assert(sizeof(struct fs_inode) == 64, "inode layout");
_Static_assert(FS_INODES * sizeof(struct fs_inode) == FS_INODE_SECTORS * SECTOR_SIZE,
               "inode table size");

#endif
