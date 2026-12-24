#include "kernel.h"

struct table_ptr {
    u16 limit;
    u32 base;
} __attribute__((packed));

// 中断描述符
struct idt_gate {
    u16 lo, selector;
    u8 zero, type;
    u16 hi;
} __attribute__((packed));

_Static_assert(sizeof(struct trap) == 76, "interrupt stack layout");
_Static_assert(__builtin_offsetof(struct trap, vector) == 48, "interrupt vector position");

// GDT存放空描述符、内核代码段和数据段、用户代码段和数据段、任务状态段描述符
static u64 gdt[] = {
    0, 0x00cf9a000000ffffULL, 0x00cf92000000ffffULL,
    0x00cffa000000ffffULL, 0x00cff2000000ffffULL, 0
};
static u32 tss[26];
static struct idt_gate idt[256];
extern u32 isr_table[];
extern void arch_gdt(const struct table_ptr *);
extern void arch_idt(const struct table_ptr *);

static void pic_write(u16 port, u8 value)
{
    outb(port, value);
    outb(0x80, 0); 
}

// 初始化GDT、IDT、8259A和PIT
void arch_init(void)
{
    u32 base = (u32)tss;
    gdt[5] = (sizeof(tss) - 1) | ((u64)(base & 0xffffff) << 16)
           | (0x89ULL << 40) | ((u64)(base >> 24) << 56);
    tss[2] = 0x10;
    tss[25] = sizeof(tss) << 16; 
    struct table_ptr gdtr = {sizeof(gdt) - 1, (u32)gdt};
    arch_gdt(&gdtr);
    // 0x80为系统调用，DPL为3，允许用户进程调用，其余中断DPL为0
    for (u32 i = 0; i < 256; ++i) {
        idt[i] = (struct idt_gate) {
            isr_table[i], 0x08, 0, i == 0x80 ? 0xee : 0x8e, isr_table[i] >> 16
        };
    }
    struct table_ptr idtr = {sizeof(idt) - 1, (u32)idt};
    arch_idt(&idtr);

    pic_write(0x20, 0x11);
    pic_write(0xa0, 0x11);
    pic_write(0x21, 0x20);
    pic_write(0xa1, 0x28);
    pic_write(0x21, 4);  
    pic_write(0xa1, 2);  
    pic_write(0x21, 1);
    pic_write(0xa1, 1);
    pic_write(0x21, 0xfe);  
    pic_write(0xa1, 0xff);
    outb(0x43, 0x36);
    outb(0x40, 11932 & 255);
    outb(0x40, 11932 >> 8);
}

// 切换进程页目录
void arch_switch(u32 *directory, u32 stack)
{
    tss[1] = stack; 
    __asm__ volatile ("mov %0,%%cr3" :: "r"(directory) : "memory");
}

void irq_ack(u32 vector)
{
    if (vector >= 0x28)
        outb(0xa0, 0x20);
    outb(0x20, 0x20);
}

// 按向量号处理中断，恢复现场
struct trap *trap_dispatch(struct trap *frame)
{
    current->frame = frame;  // 保存现场
    u32 vector = frame->vector;
    int rotate = 0;
    if (vector == 0x80) {
        rotate = syscall(frame);  // 主动让出CPU时返回1
    } else if (vector == 0x20) {
        rotate = proc_clock();  // 时间片用完时返回1
        irq_ack(vector);
    } else if (vector >= 0x21 && vector < 0x30) {
        irq_ack(vector);
    } else if (vector < 32 && (frame->cs & 3) == 3) {
        // 处理用户态缺页异常
        if (vector == 14) {
            u32 address;
            __asm__ volatile ("mov %%cr2,%0" : "=r"(address));
            if (!(frame->error & 9) && vm_fault(current, address, frame->error & 2) == 0)
                return frame;  // 调页成功
        }
        console_write("\nprocess ");
        console_number(current->pid);
        console_write(" exception ");
        console_number(vector);
        console_put('\n');
        proc_exit(current, 128 + vector);
    } else {
        console_write("\nvector ");
        console_number(vector);
        panic("unexpected kernel interrupt");
    }
    return proc_schedule(rotate);
}
