bits 32
global _start, arch_gdt, arch_idt, trap_resume, isr_table
extern __bss_start, __bss_end, kmain, trap_dispatch

section .text.entry
; 内核入口
_start:
    cld 
    mov edi, __bss_start
    mov ecx, __bss_end
    sub ecx, edi
    xor eax, eax
    rep stosb  ; 将[__bss_start, __bss_end)清零
    mov esp, boot_stack_top
    call kmain
    ud2

section .text
; 加载内核GDT，重装寄存器
arch_gdt:
    mov eax, [esp+4]  ; 栈顶为返回地址
    lgdt [eax]
    jmp 0x08:.reload
.reload:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov fs, ax
    mov gs, ax
    mov ax, 0x28
    ltr ax
    ret

; 加载中断描述符表
arch_idt:
    mov eax, [esp+4]
    lidt [eax]
    ret

; 生成中断入口
%macro ISR 1
isr%1:
%if %1 != 8 && (%1 < 10 || %1 > 14) && %1 != 17 && %1 != 21 && %1 != 29 && %1 != 30
    push dword 0
%endif
    push dword %1  ; 中断向量号
    jmp trap_common
%endmacro

%assign vector 0
%rep 256
    ISR vector
%assign vector vector+1
%endrep

; 保存中断现场，切换到内核数据段
trap_common:
    cld  ; 原方向标志保存在EFLAGS中
    pushad  ; 保存通用寄存器
    push ds
    push es
    push fs
    push gs
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    push esp  ; 栈顶指向gs
    call trap_dispatch
    mov esp, eax  ; EAX为就绪进程的中断栈帧地址
    jmp restore

trap_resume:
    mov esp, [esp+4]
; 恢复现场
restore:
    pop gs
    pop fs
    pop es
    pop ds
    popad
    add esp, 8  ; 跳过向量号和错误码
    iretd  ; 恢复EIP、CS、EFLAGS、ESP和SS

section .rodata
align 4
; 按向量号存放256个入口地址
isr_table:
%macro POINTER 1
    dd isr%1
%endmacro
%assign vector 0
%rep 256
    POINTER vector
%assign vector vector+1
%endrep

section .bss
alignb 16
    resb 8192
boot_stack_top:

section .note.GNU-stack noalloc noexec nowrite progbits
