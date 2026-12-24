bits 32
global _user_start
extern main, u_exit

section .text.entry
; 用户程序入口，初始栈顶存放参数串的地址
_user_start:
    cld
    call main
    push eax
    call u_exit
    ud2

section .note.GNU-stack noalloc noexec nowrite progbits
