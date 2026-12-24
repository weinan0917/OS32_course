#include "kernel.h"

#define PTE_P 0x001u  // 存在位，1表示页在内存中
#define PTE_W 0x002u  // 写允许位
#define PTE_U 0x004u  // 用户态访问允许位
#define PTE_A 0x020u  // 访问位
#define PTE_D 0x040u  // 脏位，写页后置1
#define PTE_ADDRESS 0xfffff000u  // 取页基址，去掉低12位

static u32 kernel_directory[1024] __attribute__((aligned(PAGE)));
static u32 identity[IDENTITY_MB / 4][1024] __attribute__((aligned(PAGE)));
static u64 clock;  // 页访问时间戳，区别于系统时钟ticks

// 建立内核页目录及二级页表，开启分页
void vm_init(void)
{
    frame_init();
    // 每张页表1024项，映射4MB，低64MB共需16张页表
    for (u32 i = 0; i < IDENTITY_MB / 4; ++i) {
        kernel_directory[i] = (u32)identity[i] | PTE_P | PTE_W;
        for (u32 j = 0; j < 1024; ++j)
            identity[i][j] = ((i * 1024 + j) * PAGE) | PTE_P | PTE_W;  // 线性地址等于物理地址，不允许用户访问
    }
    identity[0][0] = 0;  // 取消第0页映射，访问空指针时引发缺页异常
    // 将页目录基址写入CR3，置CR0的PG位和WP位
    __asm__ volatile (
        "mov %0,%%cr3\n"
        "mov %%cr0,%%eax\n"
        "or $0x80010000,%%eax\n"
        "mov %%eax,%%cr0" :: "r"(kernel_directory) : "eax", "memory");
}

// 取内核页目录基址，供0号进程使用
u32 *vm_kernel_directory(void)
{
    return kernel_directory;
}

// 为进程分配页目录，失败返回空指针
u32 *vm_create(void)
{
    u32 *directory = frame_alloc();
    if (!directory)
        return 0;
    memcpy(directory, kernel_directory, PAGE);  // 只拷贝页目录，所有进程共用内核页表
    return directory;
}

// 查找address对应的页表项，create非0且二级页表不存在时分配一张页表
static u32 *lookup_pte(struct process *p, u32 address, int create)
{
    u32 *pde = &p->directory[address >> 22];  // 高10位为页目录下标
    if (!(*pde & PTE_P)) {
        if (!create)
            return 0;
        u32 *table = frame_alloc();
        if (!table)
            return 0;
        memset(table, 0, PAGE);  // 清除分配前留下的旧页表项
        *pde = (u32)table | PTE_P | PTE_W | PTE_U;
    }
    u32 *table = (void *)(*pde & PTE_ADDRESS);
    return &table[(address >> 12) & 1023];  // 中间10位为页表下标，低12位为页内偏移
}

// 按虚拟页起始地址在进程p的驻留集中查找对应项
static struct resident_page *find_resident(struct process *p, u32 address)
{
    for (u32 i = 0; i < p->tracked; ++i)
        if (p->pages[i].address == address)
            return &p->pages[i];
    return 0;
}

// 采样页表项访问位，同一次采样中访问过的页记同一时间戳
static void sample_access_bits(struct process *p)
{
    u64 now = ++clock;
    for (u32 i = 0; i < p->tracked;) {
        struct resident_page *page = &p->pages[i];
        u32 *pte = lookup_pte(p, page->address, 0);
        // 脏页保留原映射，只从LRU候选表中移走
        if (*pte & PTE_D) {
            *page = p->pages[--p->tracked];
            continue;
        }
        ++i;
        if (*pte & PTE_A) {
            *pte &= ~PTE_A;  // 清访问位，供下次采样判断
            page->used = now;
            // 清访问位后使当前页的TLB项失效，其他进程下次装入CR3时刷新
            if (p == current)
                invalidate(page->address);
        }
    }
}

// 用局部近似LRU算法淘汰进程p的一页，返回可复用的页框地址
static void *evict_lru(struct process *p)
{
    if (!p->tracked)
        return 0;
    struct resident_page *oldest = &p->pages[0];
    for (u32 i = 1; i < p->tracked; ++i) {
        // 时间戳越小，说明上次访问越早，时间戳相同时选先找到的页
        if (p->pages[i].used < oldest->used)
            oldest = &p->pages[i];
    }
    u32 *pte = lookup_pte(p, oldest->address, 0);
    void *physical = (void *)(*pte & PTE_ADDRESS);
    *pte = 0;
    if (p == current)
        invalidate(oldest->address);
    --p->resident_count;
    *oldest = p->pages[--p->tracked];  // 用最后一项填补空位，驻留页数减1
    return physical;
}

// 时钟中断时采样各进程的访问位
void vm_sample(void)
{
    for (u32 i = 1; i < PROC_MAX; ++i) {
        struct process *p = &processes[i];
        if (p->directory)
            sample_access_bits(p);
    }
}

// 处理进程p对address的访问，write非0表示写，调页成功返回0，失败返回ERR
int vm_fault(struct process *p, u32 address, int write)
{
    u32 page = address & PTE_ADDRESS;
    // 堆顶到栈底之间的地址[heap_end, USER_STACK)不分配页框
    if (address < USER_BASE || address >= USER_TOP ||
        (address >= p->heap_end && address < USER_STACK))
        return ERR;
    // 只读区为[USER_BASE, text_end)
    if (write && page < p->text_end)
        return ERR;
    u32 *pte = lookup_pte(p, page, 1);
    if (!pte)
        return ERR;
    // 页已在内存中，内核拷贝时可直接使用
    if (*pte & PTE_P)
        return 0;
    // 候选表满或没有空闲页时先剔除脏页，剩下的干净页都能重新调入
    if (p->tracked == LRU_PAGES || !frame_free_pages())
        sample_access_bits(p);
    void *physical = p->tracked < LRU_PAGES ? frame_alloc() : 0;
    if (!physical)
        physical = evict_lru(p);
    if (!physical)
        return ERR;
    // 先将整页清零，再读入文件中属于这一页的字节，BSS、堆和栈保持为0
    memset(physical, 0, PAGE);
    u32 offset = page - USER_BASE;
    if (offset < p->image_bytes) {
        u32 count = p->image_bytes - offset;
        if (count > PAGE)
            count = PAGE;
        // 文件偏移要加上OEX1文件头的32个字节
        if (fs_read(p->executable, EXEC_HEADER_SIZE + offset, physical, count) != (int)count) {
            frame_free(physical);  // 调入失败，归还页框，原页表项不变
            return ERR;
        }
    }
    // 调入完成后填写页表项，登记虚拟页地址和访问时间
    *pte = (u32)physical | PTE_P | PTE_U | (page >= p->text_end ? PTE_W : 0);
    p->pages[p->tracked++] = (struct resident_page){page, ++clock};
    ++p->resident_count;
    if (p == current)
        invalidate(page);
    return 0;
}

// 释放进程p的用户空间，调用前应先切换到其他页目录
void vm_destroy(struct process *p)
{
    // 逐项回收页表中仍然映射的用户页，包括已从候选表移走的脏页
    for (u32 i = USER_BASE >> 22; i < USER_TOP >> 22; ++i) {
        if (!(p->directory[i] & PTE_P))
            continue;
        u32 *table = (void *)(p->directory[i] & PTE_ADDRESS);
        for (u32 j = 0; j < 1024; ++j)
            if (table[j] & PTE_P)
                frame_free((void *)(table[j] & PTE_ADDRESS));
        frame_free(table);
    }
    frame_free(p->directory);
    p->directory = 0;
    p->tracked = p->resident_count = 0;
}

// 在用户区[user, user+count)和内核缓冲区之间逐页拷贝，write非0时写用户区
static int copy_user_pages(struct process *p, u32 user, void *buffer, u32 count, int write)
{
    u8 *bytes = buffer;
    while (count) {
        u32 offset = user & (PAGE - 1);
        u32 part = PAGE - offset;  // 本页从offset起还能拷贝的字节数
        if (part > count)
            part = count;
        // 每次跨页都要重新查页表，虚拟地址连续的两页在物理内存中不一定相邻
        if ((user < p->heap_end && part > p->heap_end - user) ||
            vm_fault(p, user, write) < 0)
            return ERR;
        u32 *pte = lookup_pte(p, user, 0);
        u8 *physical = (void *)((*pte & PTE_ADDRESS) + offset);
        if (write) {
            memcpy(physical, bytes, part);
            *pte |= PTE_D;  // 经内核恒等映射写入，需给用户页表项补置脏位
        } else {
            memcpy(bytes, physical, part);
        }
        struct resident_page *page = find_resident(p, user & PTE_ADDRESS);
        if (page)
            page->used = ++clock;  // 内核代为访问时也要更新置换次序
        user += part;
        bytes += part;
        count -= part;
    }
    return 0;
}

// 从内核缓冲区in拷贝count个字节到进程p的用户地址dst
int vm_copy_to(struct process *p, u32 dst, const void *in, u32 count)
{
    return copy_user_pages(p, dst, (void *)in, count, 1);
}

// 从进程p的用户地址src拷贝count个字节到内核缓冲区out
int vm_copy_from(struct process *p, void *out, u32 src, u32 count)
{
    return copy_user_pages(p, src, out, count, 0);
}

// 从用户地址src逐字节取字符串，limit包含结束符，超长返回ERR
int vm_string(struct process *p, char *out, u32 src, u32 limit)
{
    for (u32 i = 0; i < limit; ++i) {
        if (vm_copy_from(p, &out[i], src + i, 1) < 0)
            return ERR;
        if (!out[i])
            return 0;
    }
    return ERR;
}
