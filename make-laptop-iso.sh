#!/bin/sh
# Build a boot image for a PC with a legacy BIOS, such as the Samsung R510.
# The same file works on a CD/DVD and, copied as it is, on a USB stick.
#
# Usage: ./make-laptop-iso.sh
# The "safe" menu entry starts the same kernel with one CPU and a low resolution.
# Uses jxcore and Compiler/app/isodir/code.zip; writes build/laptop/JavaOS-laptop.iso.
# Needs: i686-elf-grub, xorriso.  (MyOS.iso and run.sh are not touched.)
set -e
cd "$(dirname "$0")"
work=build/laptop
tree=$work/isodir
iso=$work/JavaOS-laptop.iso

for f in jxcore Compiler/app/isodir/code.zip; do
    [ -s "$f" ] || { echo "missing: $f"; exit 1; }
done

rm -rf "$tree" "$iso"
mkdir -p "$tree/boot/grub"
cp jxcore "$tree/jxcore"
cp Compiler/app/isodir/code.zip "$tree/code.zip"

# No "search" here: GRUB keeps the medium it was started from, so an old
# kernel on another stick can not be picked by mistake.
cat > "$tree/boot/grub/grub.cfg" <<'EOF'
set timeout=3
set default=0

menuentry "JavaOS" {
   multiboot2 /jxcore
   module2 /code.zip
}

# The screen stays as the BIOS has set it up
menuentry "JavaOS (without the graphics driver)" {
   multiboot2 /jxcore nogpu
   module2 /code.zip
}

menuentry "JavaOS (safe: one CPU, 800x600)" {
   multiboot2 /jxcore nosmp nogpu
   # must follow multiboot2, which sets the mode that the kernel asks for
   set gfxpayload=800x600x32,640x480x32,auto
   module2 /code.zip
}
EOF

# grub-mkrescue adds the matching i386-pc modules, the CD boot image and the
# MBR boot code.  Some old BIOSes only boot a stick with an active partition.
i686-elf-grub-mkrescue -o "$iso" "$tree" -- -boot_image any mbr_force_bootable=on \
    > "$work/mkrescue.log" 2>&1 || { cat "$work/mkrescue.log"; exit 1; }
[ -s "$iso" ] || { cat "$work/mkrescue.log"; exit 1; }

ls -l "$iso"
