#include "kernel.h"

#define PTE_P 0x001u
#define PTE_W 0x002u
#define PTE_U 0x004u
#define PTE_A 0x020u
#define PTE_D 0x040u
#define PTE_SWAP 0x200u
#define PTE_HISTORY 0x400u
#define PTE_ADDRESS 0xfffff000u
#define RESIDENT_BUDGET 1024u
#define RESIDENT_MIN 16u
#define RESIDENT_INITIAL 32u
#define PFF_WINDOW 32u
#define PFF_HIGH 8u
#define PFF_LOW 1u
#define PFF_STEP 16u
/* Keep enough physical pages for every PCB's directory and user page tables. */
#define KERNEL_RESERVE (PROC_MAX * 8u)

static u8 swap_used[SWAP_SLOTS];
static u32 kernel_directory[1024] __attribute__((aligned(PAGE)));
static u32 identity[IDENTITY_MB / 4][1024] __attribute__((aligned(PAGE)));
static u32 resident_budget, reserved_limits;
static u64 clock;

void vm_init(void)
{
    buddy_init();
    u32 free = buddy_free_pages();
    resident_budget = free > KERNEL_RESERVE ? free - KERNEL_RESERVE : 0;
    if (resident_budget > RESIDENT_BUDGET)
        resident_budget = RESIDENT_BUDGET;
    for (u32 i = 0; i < IDENTITY_MB / 4; ++i) {
        kernel_directory[i] = (u32)identity[i] | PTE_P | PTE_W;
        for (u32 j = 0; j < 1024; ++j)
            identity[i][j] = ((i * 1024 + j) * PAGE) | PTE_P | PTE_W;
    }
    identity[0][0] = 0;
    __asm__ volatile (
        "mov %0,%%cr3\n"
        "mov %%cr0,%%eax\n"
        "or $0x80010000,%%eax\n"
        "mov %%eax,%%cr0" :: "r"(kernel_directory) : "eax", "memory");
}

u32 *vm_kernel_directory(void)
{
    return kernel_directory;
}

u32 *vm_create(struct process *p)
{
    /* Admission reserves a resident set before the process can start running. */
    if (resident_budget - reserved_limits < RESIDENT_INITIAL)
        return 0;
    u32 *directory = buddy_alloc(0);
    if (!directory)
        return 0;
    memcpy(directory, kernel_directory, PAGE);
    p->resident_limit = RESIDENT_INITIAL;
    reserved_limits += RESIDENT_INITIAL;
    return directory;
}

static u32 *lookup_pte(struct process *p, u32 address, int create)
{
    u32 *pde = &p->directory[address >> 22];
    if (!(*pde & PTE_P)) {
        if (!create)
            return 0;
        u32 *table = buddy_alloc(0);
        if (!table)
            return 0;
        memset(table, 0, PAGE);
        *pde = (u32)table | PTE_P | PTE_W | PTE_U;
    }
    u32 *table = (void *)(*pde & PTE_ADDRESS);
    return &table[(address >> 12) & 1023];
}

static struct resident_page *resident_page(struct process *p, u32 address)
{
    for (u32 i = 0; i < p->resident_count; ++i)
        if (p->pages[i].address == address)
            return &p->pages[i];
    return 0;
}

static int swap_io(u32 slot, void *page, int write)
{
    u32 lba = SWAP_LBA + (slot - 1) * (PAGE / SECTOR_SIZE);
    u8 *data = page;
    for (u32 i = 0; i < PAGE / SECTOR_SIZE; ++i) {
        int result = write ? disk_write(lba + i, data + i * SECTOR_SIZE)
                           : disk_read(lba + i, data + i * SECTOR_SIZE);
        if (result < 0)
            return ERR;
    }
    return 0;
}

static void sample_process(struct process *p)
{
    u64 now = ++clock;
    for (u32 i = 0; i < p->resident_count; ++i) {
        struct resident_page *page = &p->pages[i];
        u32 *pte = lookup_pte(p, page->address, 0);
        if (*pte & PTE_A) {
            *pte &= ~PTE_A;
            page->used = now;
            if (p == current)
                invalidate(page->address);
        }
    }
}

/* Return the unmapped physical page to the caller for reuse or buddy_free. */
static void *evict(struct process *p)
{
    sample_process(p);
    u32 free_slot = 1;
    while (free_slot <= SWAP_SLOTS && swap_used[free_slot - 1])
        ++free_slot;
    struct resident_page *oldest = 0;
    for (u32 i = 0; i < p->resident_count; ++i) {
        struct resident_page *page = &p->pages[i];
        if (oldest && page->used >= oldest->used)
            continue;
        u32 *pte = lookup_pte(p, page->address, 0);
        if (free_slot > SWAP_SLOTS && !page->swap_slot && (*pte & PTE_D))
            continue;
        oldest = page;
    }
    if (!oldest)
        return 0;
    u32 *pte = lookup_pte(p, oldest->address, 0);
    void *physical = (void *)(*pte & PTE_ADDRESS);
    if (*pte & PTE_D) {
        u32 slot = oldest->swap_slot ? oldest->swap_slot : free_slot;
        if (swap_io(slot, physical, 1) < 0)
            return 0;
        swap_used[slot - 1] = 1;
        oldest->swap_slot = slot;
    }
    *pte = oldest->swap_slot ? (oldest->swap_slot << 12) | PTE_SWAP : PTE_HISTORY;
    if (p == current)
        invalidate(oldest->address);
    *oldest = p->pages[--p->resident_count];
    return physical;
}

static void grow_resident_set(struct process *p)
{
    u32 increase = VM_MAX_RESIDENT - p->resident_limit;
    if (increase > PFF_STEP)
        increase = PFF_STEP;
    if (increase > resident_budget - reserved_limits)
        increase = resident_budget - reserved_limits;
    p->resident_limit += increase;
    reserved_limits += increase;
}

static void shrink_resident_set(struct process *p)
{
    u32 decrease = p->resident_limit - RESIDENT_MIN;
    if (decrease > PFF_STEP)
        decrease = PFF_STEP;
    u32 target = p->resident_limit - decrease;
    /* Return unused reservation without doing disk I/O in the timer IRQ. */
    if (target < p->resident_count)
        target = p->resident_count;
    decrease = p->resident_limit - target;
    p->resident_limit = target;
    reserved_limits -= decrease;
}

void vm_sample(void)
{
    for (u32 i = 1; i < PROC_MAX; ++i) {
        struct process *p = &processes[i];
        if (p->directory)
            sample_process(p);
    }
    if (!current || !current->pid || current->state != P_RUNNING)
        return;
    /* Measure CPU service time, so sleeping processes retain their working set. */
    if (++current->sample_ticks == PFF_WINDOW) {
        if (current->refaults <= PFF_LOW)
            shrink_resident_set(current);
        current->sample_ticks = 0;
        current->refaults = 0;
    }
}

int vm_fault(struct process *p, u32 address, int write)
{
    u32 page = address & PTE_ADDRESS;
    if (address < USER_BASE || address >= USER_TOP ||
        (address >= p->heap_end && address < USER_STACK))
        return ERR;
    if (write && page < p->text_end)
        return ERR;
    u32 *pte = lookup_pte(p, page, 1);
    if (!pte)
        return ERR;
    if (*pte & PTE_P)
        return 0;
    /* Count repeated faults only. First-touch demand allocation is compulsory. */
    if ((*pte & (PTE_SWAP | PTE_HISTORY)) && ++p->refaults % PFF_HIGH == 0)
        grow_resident_set(p);
    u32 slot = *pte & PTE_SWAP ? *pte >> 12 : 0;
    void *physical = p->resident_count < p->resident_limit ? buddy_alloc(0) : 0;
    if (!physical)
        physical = evict(p);
    if (!physical)
        return ERR;
    int result = 0;
    if (slot) {
        result = swap_io(slot, physical, 0);
    } else {
        memset(physical, 0, PAGE);
        u32 offset = page - USER_BASE;
        if (offset < p->image_bytes) {
            u32 count = p->image_bytes - offset;
            if (count > PAGE)
                count = PAGE;
            if (fs_read(p->executable, EXEC_HEADER_SIZE + offset, physical, count) != (int)count)
                result = ERR;
        }
    }
    if (result < 0) {
        buddy_free(physical, 0);
        return ERR;
    }
    *pte = (u32)physical | PTE_P | PTE_U | (page >= p->text_end ? PTE_W : 0);
    p->pages[p->resident_count++] = (struct resident_page){page, slot, ++clock};
    if (p == current)
        invalidate(page);
    return 0;
}

void vm_destroy(struct process *p)
{
    for (u32 i = 0; i < p->resident_count; ++i) {
        struct resident_page *page = &p->pages[i];
        u32 *pte = lookup_pte(p, page->address, 0);
        buddy_free((void *)(*pte & PTE_ADDRESS), 0);
        if (page->swap_slot)
            swap_used[page->swap_slot - 1] = 0;
    }
    for (u32 i = USER_BASE >> 22; i < USER_TOP >> 22; ++i) {
        if (!(p->directory[i] & PTE_P))
            continue;
        u32 *table = (void *)(p->directory[i] & PTE_ADDRESS);
        for (u32 j = 0; j < 1024; ++j)
            if (table[j] & PTE_SWAP)
                swap_used[(table[j] >> 12) - 1] = 0;
        buddy_free(table, 0);
    }
    buddy_free(p->directory, 0);
    p->directory = 0;
    reserved_limits -= p->resident_limit;
    p->resident_limit = p->resident_count = p->refaults = p->sample_ticks = 0;
}

static int transfer(struct process *p, u32 user, void *buffer, u32 count, int write)
{
    u8 *bytes = buffer;
    while (count) {
        u32 offset = user & (PAGE - 1);
        u32 part = PAGE - offset;
        if (part > count)
            part = count;
        if ((user < p->heap_end && part > p->heap_end - user) ||
            vm_fault(p, user, write) < 0)
            return ERR;
        u32 *pte = lookup_pte(p, user, 0);
        u8 *physical = (void *)((*pte & PTE_ADDRESS) + offset);
        if (write) {
            memcpy(physical, bytes, part);
            /* The kernel writes through the identity mapping. */
            *pte |= PTE_D;
        } else {
            memcpy(bytes, physical, part);
        }
        resident_page(p, user & PTE_ADDRESS)->used = ++clock;
        user += part;
        bytes += part;
        count -= part;
    }
    return 0;
}

int vm_copy_to(struct process *p, u32 dst, const void *in, u32 count)
{
    return transfer(p, dst, (void *)in, count, 1);
}

int vm_copy_from(struct process *p, void *out, u32 src, u32 count)
{
    return transfer(p, src, out, count, 0);
}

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
