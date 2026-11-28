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
	src/gdt.c
	src/idt.c
	src/pmm.c
	src/pit.c
	src/pic.c
	src/heap.c
	src/task.c
	src/vmm.c
	src/fb.c
	src/pci.c
	src/cmdline.c
	src/ahci.c
	src/ide.c
	src/part.c
	src/syscall.c
	src/ps2.c
	src/layers/drivelayer.c
	src/fs/fat.c
"
ASMSRCS="
	src/boot/entry.asm
	src/switch.asm
	src/int.asm
	static/bootlogo.asm
	static/ter.asm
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
log "user as user/test.asm -> build/test.xxx"
nasm -f bin user/test.asm -o build/test.xxx
log "make iso..."
mv xyecOS.elf iso/boot/
dd if=/dev/zero of=ramdisk bs=1M count=16
mkfs.fat -F 16 -n "ramdisk" ramdisk
mcopy -i ramdisk build/test.xxx ::/
gzip ramdisk
mv ramdisk.gz iso/boot/
GRUB_RESCUE="$(command -v grub2-mkrescue || command -v grub-mkrescue)"
"$GRUB_RESCUE" iso -o xyecOS.iso
