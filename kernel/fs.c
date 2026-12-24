#include "kernel.h"

static struct fs_inode nodes[FS_INODES];
static u8 sector[SECTOR_SIZE];

void fs_init(void)
{
    struct fs_super super;
    if (disk_read(FS_LBA, sector) < 0)
        panic("cannot read superblock");
    memcpy(&super, sector, sizeof(super));
    if (super.magic != FS_MAGIC || super.version != 1 || super.inodes != FS_INODES ||
        super.data_start != FS_DATA_START || super.file_sectors != FS_FILE_SECTORS ||
        super.swap_start != SWAP_LBA || super.swap_slots != SWAP_SLOTS)
        panic("invalid filesystem");
    for (u32 i = 0; i < FS_INODE_SECTORS; ++i) {
        if (disk_read(FS_LBA + 1 + i, (u8 *)nodes + i * SECTOR_SIZE) < 0)
            panic("cannot read inode table");
    }
    if (nodes[1].type != FS_DIR || nodes[1].parent != 1)
        panic("invalid root inode");
}

static u32 child(u32 parent, const char *name)
{
    for (u32 id = 2; id < FS_INODES; ++id) {
        if (nodes[id].type && nodes[id].parent == parent && !strcmp(nodes[id].name, name))
            return id;
    }
    return 0;
}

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
            id = child(id, name);
        if (!id)
            return 0;
    }
    return id;
}

int fs_stat(u32 id, struct file_info *out)
{
    if (!id || !nodes[id].type)
        return ERR;
    out->type = nodes[id].type;
    out->size = nodes[id].size;
    memcpy(out->name, nodes[id].name, sizeof(out->name));
    return 0;
}

static u32 data_lba(u32 id, u32 offset)
{
    return FS_LBA + FS_DATA_START + id * FS_FILE_SECTORS + offset / SECTOR_SIZE;
}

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

static int executable_in_use(u32 id)
{
    for (u32 i = 1; i < PROC_MAX; ++i)
        if (processes[i].directory && processes[i].executable == id)
            return 1;
    return 0;
}

int fs_read(u32 id, u32 off, void *data, u32 count)
{
    if (!id || nodes[id].type != FS_FILE)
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

int fs_write(u32 id, u32 off, const void *data, u32 count)
{
    if (!id || nodes[id].type != FS_FILE || off > nodes[id].size || count > FS_FILE_MAX - off)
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
    if (!parent || nodes[parent].type != FS_DIR || child(parent, name))
        return ERR;
    if (fs_path(parent, prefix) < 0 || strlen(prefix) + (parent != 1) + length >= PATH_MAX)
        return ERR;
    for (u32 id = 2; id < FS_INODES; ++id) {
        if (!nodes[id].type) {
            struct fs_inode node = { .type = type, .parent = parent };
            memcpy(node.name, name, length);
            return save_node(id, node);
        }
    }
    return ERR;
}

int fs_remove(u32 id)
{
    if (id <= 1 || !nodes[id].type)
        return ERR;
    if (executable_in_use(id))
        return BUSY;
    if (nodes[id].type == FS_DIR) {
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

int fs_list(u32 id, u32 *cursor, struct file_info *out)
{
    if (!id || nodes[id].type != FS_DIR)
        return ERR;
    for (u32 i = *cursor < 2 ? 2 : *cursor; i < FS_INODES; ++i) {
        if (nodes[i].type && nodes[i].parent == id) {
            *cursor = i + 1;
            fs_stat(i, out);
            return 1;
        }
    }
    return 0;
}
