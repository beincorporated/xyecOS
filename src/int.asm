[bits 32]

extern isr_handler

%macro ISR_NOERR 1
global isr%1
isr%1:
    push dword 0
    push dword %1
    jmp isr_common
%endmacro

%macro ISR_ERR 1
global isr%1
isr%1:
    push dword %1
    jmp isr_common
%endmacro

ISR_NOERR 0   ; Divide by zero (#DE)
ISR_NOERR 1   ; Debug (#DB)
ISR_NOERR 2   ; NMI
ISR_NOERR 3   ; Breakpoint (#BP)
ISR_NOERR 4   ; Overflow (#OF)
ISR_NOERR 5   ; Bound Range Exceeded (#BR)
ISR_NOERR 6   ; Invalid Opcode (#UD)
ISR_NOERR 7   ; Device Not Available (#NM)
ISR_ERR   8   ; Double Fault (#DF, err code!)
ISR_NOERR 9   ; Coprocessor Segment Overrun
ISR_ERR   10  ; Invalid TSS (#TS, err code!)
ISR_ERR   11  ; Segment Not Present (#NP, err code!)
ISR_ERR   12  ; Stack-Segment Fault (#SS, err code!)
ISR_ERR   13  ; General Protection Fault (#GP, err code!)
ISR_ERR   14  ; Page Fault (#PF, err code!)
ISR_NOERR 15  ; Reserved
ISR_NOERR 16  ; x87 Floating-Point (#MF)
ISR_ERR   17  ; Alignment Check (#AC, err code!)
ISR_NOERR 18  ; Machine Check (#MC)
ISR_NOERR 19  ; SIMD Floating-Point (#XM / #XF)
ISR_NOERR 20  ; Virtualization Exception (#VE)
ISR_ERR   21  ; Control Protection Exception (#CP, err code!)
ISR_NOERR 22  ; Reserved
ISR_NOERR 23  ; Reserved
ISR_NOERR 24  ; Reserved
ISR_NOERR 25  ; Reserved
ISR_NOERR 26  ; Reserved
ISR_NOERR 27  ; Reserved
ISR_NOERR 28  ; Hypervisor Injection Exception (#HV)
ISR_ERR   29  ; VMM Communication Exception (#VC, err code!)
ISR_ERR   30  ; Security Exception (#SX, err code!)
ISR_NOERR 31  ; Reserved

isr_common:
    pusha
    
    push ds
    push es
    push fs
    push gs

    mov ax, 0x10
    mov ds, ax
    mov es, ax

    push esp
    call isr_handler
    add esp, 4

    pop gs
    pop fs
    pop es
    pop ds

    popa
    add esp, 8
    iret

%macro IRQ 2
global irq%1
irq%1:
    push dword 0
    push dword %2
    jmp isr_common
%endmacro

; Master PIC (IRQ 0..7 -> vectors 32..39)
IRQ 0, 32   ; PIT Timer
IRQ 1, 33   ; Keyboard
IRQ 2, 34   ; Cascade (Slave PIC)
IRQ 3, 35   ; COM2
IRQ 4, 36   ; COM1
IRQ 5, 37   ; LPT2
IRQ 6, 38   ; Floppy Disk
IRQ 7, 39   ; LPT1 / Spurious

; Slave PIC (IRQ 8..15 -> vectors 40..47)
IRQ 8, 40   ; CMOS RTC
IRQ 9, 41   ; Free / ACPI
IRQ 10, 42  ; Free / PCI
IRQ 11, 43  ; Free / PCI
IRQ 12, 44  ; PS/2 Mouse
IRQ 13, 45  ; FPU Coprocessor
IRQ 14, 46  ; Primary ATA Hard Disk
IRQ 15, 47  ; Secondary ATA Hard Disk

global isr128
;extern syscall_handler

isr128:
    push dword 0
    push dword 128

    push eax
    push ecx
    push edx
    push ebx
    push esp
    push ebp
    push esi
    push edi

    push ds
    push es
    push fs
    push gs

    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    push esp
    ;call syscall_handler
    add esp, 4

    pop gs
    pop fs
    pop es
    pop ds

    pop edi
    pop esi
    pop ebp
    add esp, 4
    pop ebx
    pop edx
    pop ecx
    pop eax

    add esp, 8
    iret
