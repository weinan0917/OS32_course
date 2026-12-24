OUTPUT_FORMAT(elf32-i386)
ENTRY(_user_start)
PHDRS {
    code PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
}
SECTIONS {
    . = 0x40000000;
    .text : { *(.text.entry) *(.text .text.*) } :code
    .rodata ALIGN(16) : { *(.rodata .rodata.*) } :code
    . = ALIGN(4096);
    __text_end = .;
    .data : { BYTE(0); *(.data .data.*) } :data
    .bss ALIGN(16) (NOLOAD) : { *(.bss .bss.*) *(COMMON) } :data
    __image_end = .;
    /DISCARD/ : { *(.eh_frame*) *(.comment) *(.note*) }
}
