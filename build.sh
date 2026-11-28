#!/bin/sh
set -e
mkdir -p build
log() {
	echo "$(date): $1"
}
log "xyecOS builder"
CC="clang"
CFLAGS="-m32 -ffreestanding -O2 -Wall -Wextra -fno-pie -fno-stack-protector -mno-sse -mno-sse2 -mno-mmx -mstack-alignment=4 -Iinc"
LDFLAGS="-m32 -nostdlib -no-pie -Wl,-T,linker.ld"
SRCS="
	src/main.c
	src/screen/screen.c
	src/screen/uart.c
	src/fb/earlyfb.c
	src/string.c
"
ASMSRCS="
	src/boot/entry.asm
	static/bootlogo.asm
"
OBJS=""
for src in $SRCS; do
	obj="build/$(basename "$src" .c).o"
	log "cc $src -> $obj"
	$CC $CFLAGS -c $src -o $obj
	OBJS="$OBJS $obj"
done
for src in $ASMSRCS; do
	obj="build/$(basename "$src" .asm).o"
	log "as $src -> $obj"
	nasm -f elf32 $src -o $obj
	OBJS="$OBJS $obj"
done
log "ld"
$CC $LDFLAGS $OBJS -o xyecOS.elf
log "make iso..."
mv xyecOS.elf iso/boot/
grub2-mkrescue iso -o xyecOS.iso
