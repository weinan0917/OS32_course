#include "os.h"

void u_exit(int status)
{
    os_call(SYS_EXIT, status, 0, 0, 0);
    __asm__ volatile ("ud2");
    __builtin_unreachable();
}

int u_wait(int pid, struct wait_info *event)
{
    int result;
    do {
        result = os_call(SYS_WAIT, pid, (u32)event, 0, 0);
    } while (result == AGAIN);
    return result;
}

int u_join(int pid)
{
    struct wait_info event;
    return u_wait(pid, &event) < 0 ? ERR : event.status;
}

int u_getch(void)
{
    int c;
    do {
        c = os_call(SYS_GETCH, 0, 0, 0, 0);
    } while (c == AGAIN);
    return c;
}

u32 u_len(const char *s)
{
    u32 n = 0;
    while (s[n])
        ++n;
    return n;
}

int u_equal(const char *a, const char *b)
{
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

void u_puts(const char *s)
{
    u_write(s, u_len(s));
}

static char *format(char *out, u32 n)
{
    char reverse[10];
    u32 i = 0;
    do {
        reverse[i++] = '0' + n % 10;
        n /= 10;
    } while (n);
    while (i)
        *out++ = reverse[--i];
    return out;
}

void u_number(int n)
{
    char buffer[12], *p = buffer;
    if (n < 0)
        *p++ = '-';
    p = format(p, n < 0 ? 0u - (u32)n : (u32)n);
    u_write(buffer, p - buffer);
}

void u_pack(char *out, const u32 *numbers, u32 count)
{
    for (u32 i = 0; i < count; ++i) {
        if (i)
            *out++ = ' ';
        out = format(out, numbers[i]);
    }
    *out = 0;
}

int u_unpack(const char *in, u32 *out, u32 count)
{
    for (u32 i = 0; i < count; ++i) {
        while (*in == ' ')
            ++in;
        if (*in < '0' || *in > '9')
            return ERR;
        u32 n = 0;
        do {
            u32 digit = *in++ - '0';
            if (n > (0x7fffffffu - digit) / 10)
                return ERR;
            n = n * 10 + digit;
        } while (*in >= '0' && *in <= '9');
        out[i] = n;
        if (*in && *in != ' ')
            return ERR;
    }
    while (*in == ' ')
        ++in;
    return *in ? ERR : 0;
}
