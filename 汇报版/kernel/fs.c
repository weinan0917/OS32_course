#include "kernel.h"

static struct fs_inode nodes[FS_INODES];  // 内存中的i节点表，下标为i节点号
static u8 sector[SECTOR_SIZE];  // 读写磁盘共用的缓冲区

// 挂载OFS1文件系统
void fs_init(void)
{
    struct fs_super super;
    if (disk_read(FS_LBA, sector) < 0)
        panic("cannot read superblock");
    memcpy(&super, sector, sizeof(super));
    if (super.magic != FS_MAGIC || super.version != 1 || super.inodes != FS_INODES ||
        super.data_start != FS_DATA_START || super.file_sectors != FS_FILE_SECTORS)
        panic("invalid filesystem");
    // 从超级块后的第一个扇区开始读入i节点表
    for (u32 i = 0; i < FS_INODE_SECTORS; ++i) {
        if (disk_read(FS_LBA + 1 + i, (u8 *)nodes + i * SECTOR_SIZE) < 0)
            panic("cannot read inode table");
    }
    // 根目录的i节点号为1，父目录仍为根目录
    if (nodes[1].type != FS_DIR || nodes[1].parent != 1)
        panic("invalid root inode");
}

// 在parent目录下按文件名查找i节点
static u32 find_child(u32 parent, const char *name)
{
    for (u32 id = 2; id < FS_INODES; ++id) {
        if (nodes[id].type && nodes[id].parent == parent && !strcmp(nodes[id].name, name))
            return id;
    }
    return 0;
}

// 按路径查找
u32 fs_lookup(u32 cwd, const char *path)
{
    if (!*path)
        return 0;
    u32 id = *path == '/' ? 1 : cwd;
    while (*path) {
        if (nodes[id].type != FS_DIR)
            return 0;
        while (*path == '/')
            ++path;
        if (!*path)
            break;
        char name[NAME_MAX + 1];
        u32 length = 0;
        while (*path && *path != '/') {
            if (length == NAME_MAX)
                return 0;
            name[length++] = *path++;
        }
        name[length] = 0;
        if (!strcmp(name, ".."))
            id = nodes[id].parent;
        else if (strcmp(name, "."))
            id = find_child(id, name);
        if (!id)
            return 0;
    }
    return id;
}

// 取文件的类型、长度和名称
int fs_stat(u32 id, struct file_info *out)
{
    if (!id)
        return ERR;
    out->type = nodes[id].type;
    out->size = nodes[id].size;
    memcpy(out->name, nodes[id].name, sizeof(out->name));
    return 0;
}

// 计算文件中偏移为offset的字节所在的扇区号
static u32 data_lba(u32 id, u32 offset)
{
    return FS_LBA + FS_DATA_START + id * FS_FILE_SECTORS + offset / SECTOR_SIZE;
}

// 将第id个i节点写回磁盘，成功后更新i节点表
static int save_node(u32 id, struct fs_inode node)
{
    u32 index = id * sizeof(node) / SECTOR_SIZE;
    memcpy(sector, (u8 *)nodes + index * SECTOR_SIZE, SECTOR_SIZE);
    memcpy(sector + id * sizeof(node) % SECTOR_SIZE, &node, sizeof(node));
    if (disk_write(FS_LBA + 1 + index, sector) < 0)
        return ERR;
    nodes[id] = node;
    return 0;
}

// 检查可执行文件是否仍被进程使用，代码页换出后还可能从该文件调入
static int executable_in_use(u32 id)
{
    for (u32 i = 1; i < PROC_MAX; ++i)
        if (processes[i].directory && processes[i].executable == id)
            return 1;
    return 0;
}

// 从文件偏移off开始读count个字节到data
int fs_read(u32 id, u32 off, void *data, u32 count)
{
    if (nodes[id].type != FS_FILE)
        return ERR;
    if (off >= nodes[id].size)
        return 0;
    if (count > nodes[id].size - off)
        count = nodes[id].size - off;
    u8 *out = data;
    for (u32 done = 0; done < count;) {
        u32 start = off % SECTOR_SIZE;
        u32 part = SECTOR_SIZE - start;
        if (part > count - done)
            part = count - done;
        if (disk_read(data_lba(id, off), sector) < 0)
            return done ? (int)done : ERR;
        memcpy(out + done, sector + start, part);
        off += part;
        done += part;
    }
    return count;
}

// 将data起始的count个字节写到文件偏移off处，允许在文件末尾追加
int fs_write(u32 id, u32 off, const void *data, u32 count)
{
    if (nodes[id].type != FS_FILE || off > nodes[id].size || count > FS_FILE_MAX - off)
        return ERR;
    if (executable_in_use(id))
        return BUSY;
    const u8 *in = data;
    u32 done = 0;
    while (done < count) {
        u32 start = off % SECTOR_SIZE;
        u32 part = SECTOR_SIZE - start;
        if (part > count - done)
            part = count - done;
        if (part != SECTOR_SIZE) {
            if (start || off < nodes[id].size) {
                if (disk_read(data_lba(id, off), sector) < 0)
                    break;
            } else {
                memset(sector, 0, sizeof(sector));
            }
        }
        memcpy(sector + start, in + done, part);
        if (disk_write(data_lba(id, off), sector) < 0)
            break;
        off += part;
        done += part;
    }
    if (off > nodes[id].size) {
        struct fs_inode node = nodes[id];
        node.size = off;
        if (save_node(id, node) < 0)
            return ERR;
    }
    return done || !count ? (int)done : ERR;
}

int fs_path(u32 id, char out[PATH_MAX])
{
    u32 start = PATH_MAX - 1;
    out[start] = 0;
    do {
        u32 length = id == 1 ? 0 : strlen(nodes[id].name);
        if (length + 1 > start)
            return ERR;
        start -= length;
        memcpy(out + start, nodes[id].name, length);
        out[--start] = '/';
        id = nodes[id].parent;
    } while (id != 1);
    for (u32 i = 0; i < PATH_MAX - start; ++i)
        out[i] = out[start + i];
    return 0;
}

// 创建普通文件或目录
int fs_create(u32 cwd, const char *path, u32 type)
{
    if (type != FS_FILE && type != FS_DIR)
        return ERR;
    const char *name = path;
    for (const char *p = path; *p; ++p)
        if (*p == '/')
            name = p + 1;
    u32 length = strlen(name);
    if (!length || length > NAME_MAX || !strcmp(name, ".") || !strcmp(name, ".."))
        return ERR;
    u32 parent = cwd;
    char prefix[PATH_MAX];
    if (name != path) {
        memcpy(prefix, path, name - path);
        prefix[name - path] = 0;
        parent = fs_lookup(cwd, prefix);
    }
    if (nodes[parent].type != FS_DIR || find_child(parent, name))
        return ERR;
    // 检查完整路径长度
    if (fs_path(parent, prefix) < 0 || strlen(prefix) + (parent != 1) + length >= PATH_MAX)
        return ERR;
    // 从2号i节点开始查找空闲项
    for (u32 id = 2; id < FS_INODES; ++id) {
        if (!nodes[id].type) {
            struct fs_inode node = { .type = type, .parent = parent };
            memcpy(node.name, name, length);
            return save_node(id, node);
        }
    }
    return ERR;
}

// 删除文件或空目录
int fs_remove(u32 id)
{
    if (id == 1)
        return ERR;
    if (executable_in_use(id))
        return BUSY;
    if (nodes[id].type == FS_DIR) {
        // 先检查是否为空目录，再检查是否被用作进程的工作目录
        for (u32 i = 2; i < FS_INODES; ++i)
            if (nodes[i].type && nodes[i].parent == id)
                return BUSY;
        for (u32 i = 0; i < PROC_MAX; ++i)
            if (processes[i].state != P_FREE && processes[i].state != P_ZOMBIE &&
                processes[i].cwd == id)
                return BUSY;
    }
    return save_node(id, (struct fs_inode){0});
}

// 从cursor指定的i节点开始查找子项
int fs_list(u32 id, u32 *cursor, struct file_info *out)
{
    if (nodes[id].type != FS_DIR)
        return ERR;
    for (u32 i = *cursor < 2 ? 2 : *cursor; i < FS_INODES; ++i) {
        if (nodes[i].type && nodes[i].parent == id) {
            *cursor = i + 1;  // 下次从当前i节点的后一项继续查找
            fs_stat(i, out);
            return 1;
        }
    }
    return 0;
}
