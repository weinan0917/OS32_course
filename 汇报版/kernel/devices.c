#include "kernel.h"

static volatile u16 *const vga = (void *)0xb8000;
static u32 cursor;  // 光标位置
static int serial_present;

// 初始化COM1串口
void serial_init(void)
{
    outb(0x3f9, 0);
    outb(0x3fb, 0x80);
    outb(0x3f8, 1);
    outb(0x3f9, 0);
    outb(0x3fb, 3); 
    outb(0x3fa, 0xc7);
    outb(0x3fc, 0x0b);
    serial_present = inb(0x3fd) != 0xff;
}

// 取字符串长度
u32 strlen(const char *s)
{
    const char *start = s;
    while (*s)
        ++s;
    return s - start;
}

// 逐字节比较两个字符串，返回首个不同字节的差值，相同返回0
int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return (u8)*a - (u8)*b;
}

// 向串口和VGA终端输出
void console_put(char c)
{
    if (serial_present) {
        while (!(inb(0x3fd) & 0x20))
            ;
        outb(0x3f8, c);
    }
    if (c == '\n')
        cursor += 80 - cursor % 80;
    else {
        vga[cursor++] = 0x0700 | (u8)c;
    }
	
    if (cursor >= 2000) {
        for (u32 pos = 0; pos < 1920; ++pos)
            vga[pos] = vga[pos + 80];
        for (u32 pos = 1920; pos < 2000; ++pos)
            vga[pos] = 0x0720;
        cursor -= 80;
    }
    // 分别写入硬件光标位置的高8位和低8位
    outb(0x3d4, 14);
    outb(0x3d5, cursor >> 8);
    outb(0x3d4, 15);
    outb(0x3d5, cursor);
}

// 输出以0结束的字符串
void console_write(const char *s)
{
    while (*s)
        console_put(*s++);
}

// 将n按十进制输出
void console_number(u32 n)
{
    char digits[10];
    u32 i = 0;
    do {
        digits[i++] = '0' + n % 10;
        n /= 10;
    } while (n);
    while (i)
        console_put(digits[--i]);
}

// 输出内核错误信息
void panic(const char *message)
{
    console_write("\nPANIC ");
    console_write(message);
    console_put('\n');
    for (;;)
        __asm__ volatile ("cli; hlt");
}

static void ata_delay(void)
{
    for (int i = 0; i < 4; ++i)
        inb(0x3f6);
}

static int ata_wait(u8 drq)
{
    for (u32 i = 0; i < 1000000; ++i) {
        u8 status = inb(0x1f7);
        if (!status || status == 0xff)
            return ERR;
        if (!(status & 0x80)) {
            if (status & 0x21)
                return ERR;
            if ((status & 8) == drq)
                return 0;
        }
    }
    return ERR;
}

static int ata_command(u32 lba, u8 command)
{
    outb(0x3f6, 2);  // 屏蔽硬盘中断，采用轮询方式
    outb(0x1f6, 0xe0 | (lba >> 24));
    ata_delay();
    if (ata_wait(0) < 0)
        return ERR;
    outb(0x1f2, 1);
    // 从低到高写入LBA的其余24位
    outb(0x1f3, lba);
    outb(0x1f4, lba >> 8);
    outb(0x1f5, lba >> 16);
    outb(0x1f7, command);
    ata_delay();
    return ata_wait(8);
}

// 从lba指定的扇区读512字节到sector
int disk_read(u32 lba, void *sector)
{
    if (ata_command(lba, 0x20) < 0)
        return ERR;
    u32 words = 256;
    __asm__ volatile ("rep insw" : "+D"(sector), "+c"(words) : "d"((u16)0x1f0) : "memory");
    ata_delay();
    return ata_wait(0);
}

// 将sector起始的512字节写入lba指定的扇区
int disk_write(u32 lba, const void *sector)
{
    if (ata_command(lba, 0x30) < 0)
        return ERR;
    u32 words = 256;
    __asm__ volatile ("rep outsw" : "+S"(sector), "+c"(words) : "d"((u16)0x1f0) : "memory");
    ata_delay();
    if (ata_wait(0) < 0)
        return ERR;
    outb(0x1f7, 0xe7);
    ata_delay();
    return ata_wait(0);
}
