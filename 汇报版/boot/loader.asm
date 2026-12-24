bits 16
org 0x8000

%define E820_COUNT 0x5000
%define E820_ENTRIES 0x5004
%define KERNEL_STAGE 0x10000
%define KERNEL_START 0x100000

    mov [boot_drive], dl  ; DL是BIOS给的盘号
    xor ax, ax
    mov es, ax
    mov dword [E820_COUNT], 0
    xor ebx, ebx
    mov di, E820_ENTRIES
.e820:
    mov dword [es:di+20], 1
    mov eax, 0xe820
    mov edx, 0x534d4150
    mov ecx, 24
    int 0x15
    jc .memory_done
    cmp eax, 0x534d4150
    jne boot_error
    cmp ecx, 20
    jb boot_error
    test byte [es:di+20], 1
    jz .next_memory
    inc dword [E820_COUNT]
    add di, 24
    cmp dword [E820_COUNT], 64
    je .memory_done
.next_memory:
    test ebx, ebx
    jnz .e820
.memory_done:
    cmp dword [E820_COUNT], 0
    je boot_error
    mov cx, KERNEL_SECTORS
.read_sector:
    push cx
    mov word [packet+2], 1
    mov dl, [boot_drive]
    mov si, packet
    mov ah, 0x42
    int 0x13
    pop cx
    jc boot_error
    add word [packet+6], 0x20
    inc dword [packet+8]
    loop .read_sector

    mov ax, 0x0003
    int 0x10
    cli
    in al, 0x92
    or al, 2
    and al, 0xfe
    out 0x92, al
    lgdt [gdtr]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp 0x08:protected

boot_error:
    int 0x10
    cli
.halt:
    hlt
    jmp .halt

align 4
packet:
    db 16, 0
    dw 1
    dw 0, KERNEL_STAGE >> 4
    dq 9
boot_drive: db 0
align 8
gdt:
    dq 0, 0x00cf9a000000ffff, 0x00cf92000000ffff
gdtr:
    dw gdtr-gdt-1
    dd gdt
; 保护模式
bits 32
protected:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x90000
    cld
    ; 进保护模式后按链接地址加载内核
    mov esi, KERNEL_STAGE
    mov edi, KERNEL_START
    mov ecx, KERNEL_SECTORS * 128
    rep movsd
    mov eax, KERNEL_START  ; 内核入口地址
    jmp eax

times 4096-($-$$) db 0
