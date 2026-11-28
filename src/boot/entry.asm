bits 32

MAGIC       equ 0xe85250d6
ARCH        equ 0
LENGTH      equ multiboot_end - multiboot_start
CHECKSUM    equ -(MAGIC + ARCH + LENGTH)

section .multiboot_header
align 8
multiboot_start:
    dd MAGIC
    dd ARCH
    dd LENGTH
    dd CHECKSUM

	align 8
	dw 5
	dw 0
	dd 20
	dd 0
	dd 0
	dd 32
	
	align 8
    dw 0
    dw 0
    dd 8
multiboot_end:

section .text
global _start
extern kmain

_start:
    ; eax = 0x36d76289 (Multiboot2 magic)
    ; ebx = pointer to multiboot2 info structure

    mov esp, stack_top

    push ebx ; uint32_t addr
    push eax ; uint32_t magic

    call kmain

    cli
.halt:
    hlt
    jmp .halt

section .bss
align 16
stack_bottom:
    resb 16384
stack_top:
