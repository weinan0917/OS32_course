#include "kernel.h"

static volatile u16 *const vga = (void *)0xb8000;
static u32 cursor;
static int serial_present;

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
    if (serial_present)
        outb(0x3f9, 1);
}

u32 strlen(const char *s)
{
    const char *start = s;
    while (*s)
        ++s;
    return s - start;
}

int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return (u8)*a - (u8)*b;
}

void console_put(char c)
{
    if (serial_present) {
        while (!(inb(0x3fd) & 0x20))
            ;
        outb(0x3f8, c);
    }
    if (c == '\n')
        cursor += 80 - cursor % 80;
    else if (c == '\b') {
        if (cursor)
            vga[--cursor] = 0x0720;
    } else {
        vga[cursor++] = 0x0700 | (u8)c;
    }
    if (cursor >= 2000) {
        for (u32 pos = 0; pos < 1920; ++pos)
            vga[pos] = vga[pos + 80];
        for (u32 pos = 1920; pos < 2000; ++pos)
            vga[pos] = 0x0720;
        cursor -= 80;
    }
    outb(0x3d4, 14);
    outb(0x3d5, cursor >> 8);
    outb(0x3d4, 15);
    outb(0x3d5, cursor);
}

void console_write(const char *s)
{
    while (*s)
        console_put(*s++);
}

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

void panic(const char *message)
{
    console_write("\nPANIC ");
    console_write(message);
    console_put('\n');
    for (;;)
        __asm__ volatile ("cli; hlt");
}

static const char plain[] =
    "\0\0331234567890-=\b\tqwertyuiop[]\n\0asdfghjkl;'\x60\0\\zxcvbnm,./\0*\0 ";
static const char shifted[] =
    "\0\033!@#$%^&*()_+\b\tQWERTYUIOP{}\n\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";
static u8 keys[128], head, tail, shifts, caps, extended;

static void input_char(char c)
{
    u8 next = (head + 1) & 127;
    if (c && next != tail) {
        keys[head] = c;
        head = next;
        proc_wake(W_KEY, 0);
    }
}

void serial_irq(void)
{
    while (inb(0x3fd) & 1) {
        char c = inb(0x3f8);
        input_char(c == '\r' ? '\n' : c);
    }
}

void keyboard_irq(void)
{
    u8 code = inb(0x60);
    if (code == 0xe0 || code == 0xe1) {
        extended = code == 0xe0 ? 1 : 5;
        return;
    }
    if (extended) {
        --extended;
        return;
    }
    u8 scan = code & 0x7f;
    if (scan == 0x2a || scan == 0x36) {
        u8 mask = scan == 0x2a ? 1 : 2;
        if (code & 0x80)
            shifts &= ~mask;
        else
            shifts |= mask;
        return;
    }
    if (code & 0x80)
        return;
    if (scan == 0x3a) {
        caps ^= 1;
        return;
    }
    if (scan >= sizeof(plain) - 1)
        return;
    char c = plain[scan];
    int letter = c >= 'a' && c <= 'z';
    if (!!shifts ^ (letter && caps))
        c = shifted[scan];
    input_char(c);
}

int keyboard_get(void)
{
    if (head == tail)
        return AGAIN;
    int c = keys[tail];
    tail = (tail + 1) & 127;
    return c;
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
    outb(0x3f6, 2);
    outb(0x1f6, 0xe0 | (lba >> 24));
    ata_delay();
    if (ata_wait(0) < 0)
        return ERR;
    outb(0x1f2, 1);
    outb(0x1f3, lba);
    outb(0x1f4, lba >> 8);
    outb(0x1f5, lba >> 16);
    outb(0x1f7, command);
    ata_delay();
    return ata_wait(8);
}

int disk_read(u32 lba, void *sector)
{
    if (ata_command(lba, 0x20) < 0)
        return ERR;
    u32 words = 256;
    __asm__ volatile ("rep insw" : "+D"(sector), "+c"(words) : "d"((u16)0x1f0) : "memory");
    ata_delay();
    return ata_wait(0);
}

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
