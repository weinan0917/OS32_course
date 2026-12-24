OUTPUT_FORMAT(elf32-i386)
ENTRY(_user_start)
PHDRS {
    code PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
}
SECTIONS {
    . = 0x40000000;  /* 用户程序起始地址，与USER_BASE相同 */
    .text : { *(.text.entry) *(.text .text.*) } :code
    .rodata ALIGN(16) : { *(.rodata .rodata.*) } :code
    /* 只读区末尾按页对齐，下一页开始放可写数据 */
    . = ALIGN(4096);
    __text_end = .;
    .data : { BYTE(0); *(.data .data.*) } :data  /* 无初始化数据时也保留1字节 */
    /* BSS只分配内存空间，不写入可执行文件 */
    .bss ALIGN(16) (NOLOAD) : { *(.bss .bss.*) *(COMMON) } :data
    __image_end = .;  /* 减去USER_BASE得到映像在内存中的字节数 */
    /DISCARD/ : { *(.eh_frame*) *(.comment) *(.note*) }
}
