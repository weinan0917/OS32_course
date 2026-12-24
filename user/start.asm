bits 32
global _user_start
extern main, u_exit

section .text.entry
_user_start:
    cld
    call main
    push eax
    call u_exit
    ud2

section .note.GNU-stack noalloc noexec nowrite progbits
