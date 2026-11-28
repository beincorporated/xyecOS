[bits 32]
section .rodata

global ter_psf_start
global ter_psf_end
ter_psf_start:
    incbin "static/ter.psf"
ter_psf_end:
