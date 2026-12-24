#include "os.h"

// 结束当前进程，将status的低8位作为退出码
void u_exit(int status)
{
    os_call(SYS_EXIT, status, 0, 0, 0);
    __asm__ volatile ("ud2");
    __builtin_unreachable();
}

// 等待子进程退出，成功后event中存放子进程号和退出码
int u_wait(int pid, struct wait_info *event)
{
    int result;
    do {
        result = os_call(SYS_WAIT, pid, (u32)event, 0, 0);
    } while (result == AGAIN);  // 阻塞后被唤醒，重新查找已退出的子进程
    return result;
}

// 取进程号为pid的子进程退出码，等待失败返回ERR
int u_join(int pid)
{
    struct wait_info event;
    return u_wait(pid, &event) < 0 ? ERR : event.status;
}

// 取字符串长度，不包括末尾的0
u32 u_len(const char *s)
{
    u32 n = 0;
    while (s[n])
        ++n;
    return n;
}

// 比较字符串a和b，相同返回1，否则返回0
int u_equal(const char *a, const char *b)
{
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

// 将字符串s写到终端
void u_puts(const char *s)
{
    u_write(s, u_len(s));
}

// 将n转换为十进制字符串写入out，返回下一个可写位置
static char *format(char *out, u32 n)
{
    char reverse[10];
    u32 i = 0;
    do {
        reverse[i++] = '0' + n % 10;
        n /= 10;
    } while (n);
    // 取余时先得到个位，按相反顺序拷贝到out
    while (i)
        *out++ = reverse[--i];
    return out;
}

// 按十进制输出有符号整数n
void u_number(int n)
{
    char buffer[12], *p = buffer;
    if (n < 0)
        *p++ = '-';
    // 用无符号减法取绝对值，避免最小负整数取反时溢出
    p = format(p, n < 0 ? 0u - (u32)n : (u32)n);
    u_write(buffer, p - buffer);
}

// 将count个整数转为一串用空格隔开的参数，供子进程读取
void u_pack(char *out, const u32 *numbers, u32 count)
{
    for (u32 i = 0; i < count; ++i) {
        if (i)
            *out++ = ' ';
        out = format(out, numbers[i]);
    }
    *out = 0;
}

// 从in中取count个非负整数存入out，参数个数或格式不符返回ERR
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
            // 先判断n*10+digit是否超过0x7fffffff，再做乘加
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
