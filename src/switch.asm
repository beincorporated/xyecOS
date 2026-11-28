[bits 32]
global switch_context
section .text
; void switch_context(uint32_t *old_esp, uint32_t new_esp, uint32_t new_cr3)
switch_context:
    push ebp
    push ebx
    push esi
    push edi

    mov eax, [esp + 20]
    mov edx, [esp + 24]
    mov ecx, [esp + 28]

    mov [eax], esp

    mov esp, edx

    test ecx, ecx
    jz .skip_cr3
    mov eax, cr3
    cmp eax, ecx
    je .skip_cr3
    mov cr3, ecx

.skip_cr3:
    pop edi
    pop esi
    pop ebx
    pop ebp

    ret

global gdt_flush
gdt_flush:
    mov eax, [esp + 4]
    lgdt [eax]

    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    jmp 0x08:.reload_cs
.reload_cs:
    ret

global tss_flush
tss_flush:
    mov ax, 0x28
    ltr ax
    ret

global enter_user_mode
enter_user_mode:
    mov ax, 0x23
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    iret
