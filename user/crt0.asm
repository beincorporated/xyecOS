[bits 32]
section .text.entry
global _start
extern main

_start:
    call main
    mov ebx, eax
    mov eax, 1
    int 0x80
.hang:
    jmp .hang
