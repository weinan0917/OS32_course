#include "os.h"

// 在新目录下按相对路径创建、读写和删除文件
static int file_test(void)
{
    char path[PATH_MAX];
    if (u_create("/verify", FS_DIR) || u_cd("/verify") ||
        u_pwd(path, sizeof(path)) || !u_equal(path, "/verify"))
        return ERR;

    // 先写510字节，再从文件末尾追加10字节，跨过第一个扇区
    char data[510], copy[520];
    for (u32 i = 0; i < 510; ++i)
        data[i] = 'a' + i % 26;
    struct file_info info;
    if (u_create("note", FS_FILE) || u_writefile("note", 0, data, 510) != 510 ||
        u_stat("note", &info) || u_writefile("note", info.size, "hello-os32", 10) != 10)
        return ERR;

    // 列出目录下的文件和子目录
    u32 cursor = 0;
    if (u_list(".", &cursor, &info) != 1 || !u_equal(info.name, "note") ||
        info.size != sizeof(copy) || u_read("/verify/note", 0, copy, sizeof(copy)) != sizeof(copy))
        return ERR;
    for (u32 i = 0; i < 510; ++i)
        if (copy[i] != data[i])
            return ERR;
    for (u32 i = 0; i < 10; ++i)
        if (copy[510 + i] != "hello-os32"[i])
            return ERR;
    u_puts("/verify/note 520 bytes: append + read PASS\n");
    if (u_remove("note") || u_cd("/") || u_remove("/verify"))
        return ERR;
    return u_stat("/verify", &info) == ERR ? 0 : ERR;
}

// 第一次启动写入标记，后续启动只读回并比较
static int persistence(void)
{
    struct file_info info;
    const char *path = "/persist";
    if (u_stat(path, &info) == ERR) {
        if (u_create(path, FS_FILE) || u_writefile(path, 0, "reboot-ok", 9) != 9)
            return ERR;
        u_puts("/persist: saved reboot-ok\n");
    } else {
        char text[10] = {0};
        if (info.size != 9 || u_read(path, 0, text, 9) != 9 || !u_equal(text, "reboot-ok"))
            return ERR;
        u_puts("/persist: read back reboot-ok\n");
    }
    return 0;
}

int main(const char *arg)
{
    if (file_test() || persistence())
        return 1;
    u_puts("fstest PASS: directory, write, read, list, remove\n");
    return 0;
}
