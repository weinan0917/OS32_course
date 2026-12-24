bits 16
org 0x7c00
    jmp 0x0000:start
start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7c00
    cld
    sti
    push dx
    mov bx, 0x55aa
    mov ah, 0x41
    int 0x13
    pop dx
    jc disk_error
    cmp bx, 0xaa55
    jne disk_error
    test cx, 1
    jz disk_error
    push dx
    mov si, packet
    mov ah, 0x42
    int 0x13
    pop dx
    jc disk_error
    jmp 0x0000:0x8000


disk_error:
    xor bx, bx
    mov ax, 0x0e45
    int 0x10
    cli
.halt:
    hlt
    jmp .halt

align 4
packet:       
    db 16, 0
    dw 8
    dw 0x8000, 0
    dq 1

times 446-($-$$) db 0
    db 0x80, 0xfe, 0xff, 0xff, 0x7f, 0xfe, 0xff, 0xff
    dd 2048, 65536-2048
times 510-($-$$) db 0
    dw 0xaa55
