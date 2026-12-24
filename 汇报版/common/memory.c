#include "abi.h"

// 将地址为[data, data+value)的部分内存用value低8位字节填充
void *memset(void *data, int value, u32 count){
    u8 *p = data;
    while (count--)
        *p++ = value;
    return data;
}

// 将[src, src+count)的count个字节正向拷贝到[dst, dst+count),不处理交集部分
void *memcpy(void *dst, const void *src, u32 count){
    u8 *out = dst;
    const u8 *in = src;
    while (count--)
        *out++ = *in++;
    return dst;
}

// 将[src, src+count)的count个字节拷贝到[dst, dst+count)，处理交集部分
void *memmove(void *dst, const void *src, u32 count){
    // dst<=src时正向拷，否则反向拷
    if ((u32)dst <= (u32)src)
        return memcpy(dst, src, count);
    u8 *out = dst;
    const u8 *in = src;
    while (count){
        --count;
        out[count] = in[count];
    }
    return dst;
}

// 逐字节比较[a, a+count)和[b, b+count)，返回第一个不同字节的差值，若均相同返回0
int memcmp(const void *a, const void *b, u32 count)
{
    const u8 *first=a, *second=b;
    while (count--){
        int difference = *first++ - *second++;
        if (difference)
            return difference;
    }
    return 0;
}
