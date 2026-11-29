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
	src/kbd.c
	src/wm.c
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

USER_CFLAGS="-m32 -ffreestanding -O2 -Wall -Wextra -fno-pie -fno-stack-protector -mno-sse -mno-sse2 -mno-mmx -mstack-alignment=4 -Iuser"
USER_LDFLAGS="-m32 -nostdlib -no-pie -Wl,-T,user/linker.ld"
OBJCOPY="$(command -v objcopy || command -v llvm-objcopy)"

nasm -f elf32 user/crt0.asm -o build/user_crt0.o
$CC $USER_CFLAGS -c user/sys.c -o build/user_sys.o
$CC $USER_CFLAGS -c user/libgui.c -o build/user_libgui.o

for app in welcome note filemanager partedit calc terminal sysinfo; do
	log "user cc user/$app.c -> build/$app.xxx"
	$CC $USER_CFLAGS -c "user/$app.c" -o "build/user_$app.o"
	$CC $USER_LDFLAGS build/user_crt0.o build/user_sys.o build/user_libgui.o "build/user_$app.o" -o "build/$app.elf"
	"$OBJCOPY" -O binary "build/$app.elf" "build/$app.xxx"
done

log "make iso..."
mv xyecOS.elf iso/boot/
rm -f ramdisk ramdisk.gz
dd if=/dev/zero of=ramdisk bs=1M count=16
mkfs.fat -F 16 -n "ramdisk" ramdisk
mmd -i ramdisk ::/apps
mcopy -i ramdisk build/note.xxx ::/apps
mcopy -i ramdisk build/welcome.xxx ::/apps
mcopy -i ramdisk build/filemanager.xxx ::/apps
mcopy -i ramdisk build/partedit.xxx ::/apps
mcopy -i ramdisk build/calc.xxx ::/apps
mcopy -i ramdisk build/terminal.xxx ::/apps
mcopy -i ramdisk build/sysinfo.xxx ::/apps
gzip ramdisk
mv ramdisk.gz iso/boot/
GRUB_RESCUE="$(command -v grub2-mkrescue || command -v grub-mkrescue)"
"$GRUB_RESCUE" iso -o xyecOS.iso
