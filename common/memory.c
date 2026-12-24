#include "abi.h"

void *memset(void *data, int value, u32 count)
{
    u8 *p = data;
    while (count--)
        *p++ = value;
    return data;
}

void *memcpy(void *dst, const void *src, u32 count)
{
    u8 *out = dst;
    const u8 *in = src;
    while (count--)
        *out++ = *in++;
    return dst;
}

void *memmove(void *dst, const void *src, u32 count)
{
    if ((u32)dst <= (u32)src)
        return memcpy(dst, src, count);
    u8 *out = dst;
    const u8 *in = src;
    while (count) {
        --count;
        out[count] = in[count];
    }
    return dst;
}

int memcmp(const void *a, const void *b, u32 count)
{
    const u8 *first = a, *second = b;
    while (count--) {
        int difference = *first++ - *second++;
        if (difference)
            return difference;
    }
    return 0;
}
