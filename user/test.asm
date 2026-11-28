[bits 32]
[org 0x40000000]

start:
	xor eax,eax
.l:
	inc eax
	int 0x80
	jmp .l
