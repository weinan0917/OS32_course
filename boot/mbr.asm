bits 16  ; 生成16位实模式代码
org 0x7c00  ; 加载到物理地址0x7c00

    jmp 0x0000:start  ; CS:IP初始化为0
start:
	; 初始化寄存器
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7c00
    cld
    sti
	push dx  ; 保存dl
    mov si, packet  ; SI指向磁盘地址包
    mov ah, 0x42  ; AH=42h
    int 0x13  ; 调用BIOS磁盘中断
	pop dx  ; 恢复dl
    jc disk_error  ; 读盘报错
    jmp 0x0000:0x8000  ; 跳转到引导程序

disk_error:
    xor bx, bx	; 页号=0
    mov ax, 0x0e45  ; AH=0x0E
    int 0x10  ; 打印E报错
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
