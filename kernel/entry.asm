bits 32
global _start, arch_gdt, arch_idt, trap_resume, isr_table
extern __bss_start, __bss_end, kmain, trap_dispatch

section .text.entry
_start:
    cld
    mov edi, __bss_start
    mov ecx, __bss_end
    sub ecx, edi
    xor eax, eax
    rep stosb
    mov esp, boot_stack_top
    call kmain
    ud2

section .text
arch_gdt:
    mov eax, [esp+4]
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

arch_idt:
    mov eax, [esp+4]
    lidt [eax]
    ret

%macro ISR 1
isr%1:
%if %1 != 8 && (%1 < 10 || %1 > 14) && %1 != 17 && %1 != 21 && %1 != 29 && %1 != 30
    push dword 0
%endif
    push dword %1
    jmp trap_common
%endmacro

%assign vector 0
%rep 256
    ISR vector
%assign vector vector+1
%endrep

trap_common:
    cld
    ; Match struct trap so C can return another process's saved frame.
    pushad
    push ds
    push es
    push fs
    push gs
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    push esp
    call trap_dispatch
    mov esp, eax
    jmp restore

trap_resume:
    mov esp, [esp+4]
restore:
    pop gs
    pop fs
    pop es
    pop ds
    popad
    add esp, 8
    iretd

section .rodata
align 4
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
