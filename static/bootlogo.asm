section .rodata

global logo_qoi_start
global logo_qoi_end
global logo_qoi_len

align 4
logo_qoi_start:
    incbin "static/bootlogo.qoi"
logo_qoi_end:

logo_qoi_len: dd logo_qoi_end - logo_qoi_start
