#!/bin/sh
# Build the bootable ISO image for the JX/JavaOS kernel.

# building the iso file
mkdir -p Compiler/app/isodir/boot/grub
#make
strip jxcore 2>/dev/null || true
cp jxcore Compiler/app/isodir/jxcore
mcopy -o -i bbai-sd.img@@1048576 jxcore ::
cd Compiler
#ant clean run
mcopy -o -i ../bbai-sd.img@@1048576 app/isodir/code.zip ::
cd app/isodir
#zip -0 uncompressed.zip *.jll
#cat uncompressed.zip | gzip --fast -c > ../code.zip
#cd ../..

# Build a dual-boot ISO with matching BIOS and UEFI GRUB modules. The checked-in
# x86_64-efi modules are older than the installed x86_64-elf GRUB, so generate a
# fresh EFI image (and use its matching modules) in a staging tree first.
#GRUB_LIB="$(brew --prefix x86_64-elf-grub)/lib/x86_64-elf/grub"
#STAGE="$(mktemp -d)"
# CWD is Compiler/app/isodir here; copy the whole tree into the staging dir.
#cp -R . "$STAGE/isodir"
# Refresh the EFI modules BEFORE grub-mkrescue runs (it needs them to build the
# EFI boot image /efi.img inside efi-only.iso).
#rm -rf "$STAGE/isodir/boot/grub/x86_64-efi"
#cp -R "$GRUB_LIB/x86_64-efi" "$STAGE/isodir/boot/grub/"
#x86_64-elf-grub-mkrescue -o "$STAGE/efi-only.iso" "$STAGE/isodir"
#xorriso -indev "$STAGE/efi-only.iso" -osirrox on -extract /efi.img "$STAGE/isodir/efi.img"
#xorriso -as mkisofs -V ISOIMAGE -o ../MyOS.iso \
    #-b boot/grub/i386-pc/eltorito.img -no-emul-boot -boot-load-size 4 -boot-info-table \
    #-eltorito-alt-boot -e efi.img -no-emul-boot "$STAGE/isodir"

# The staged tree copies read-only GRUB modules, so restore write permission
# before removing the temporary directory.
#chmod -R u+w "$STAGE" 2>/dev/null || true
#rm -rf "$STAGE"

# back at the repository root for the qemu paths below
cd ../../..

# run it in qemu
# NOTE: the kernel sizes its heap from the multiboot memory map; QEMU's default
# of 128MB RAM is not enough and the kernel dies in an assertion loop (black screen).
# NOTE: -boot d, because the kernel itself lives on the ISO while bbai-sd.img only
# holds the data partition.
# NOTE: -device pcnet, because the network stack only has a driver for AMD
# PCnet (PCI 1022:2000); QEMU user networking provides an AMD PCnet-compatible card.
# NOTE: we use legacy BIOS (no -bios/UEFI pflash) so -boot d boots from the ISO
# CD-ROM rather than from bbai-sd.img, which holds a stale kernel image.
qemu-system-x86_64 \
    -bios OVMF.bin \
    -cdrom Compiler/app/MyOS.iso -boot order=dc \
    -machine pc \
 ß   -m 2G \
    -smp 2 \
    -usb \
    -device usb-tablet,bus=usb-bus.0 \
    -device ich9-usb-ehci1,id=usb-controller-0 \
    -device ich9-usb-uhci1,masterbus=usb-controller-0.0,firstport=0,multifunction=on \
    -device ich9-usb-uhci2,masterbus=usb-controller-0.0,firstport=2,multifunction=on \
    -device ich9-usb-uhci3,masterbus=usb-controller-0.0,firstport=4,multifunction=on \
    -device usb-storage,drive=drive26327E2E-FDB0-4934-8F51-16BFDB8B89DF,removable=true \
    -drive if=none,media=disk,id=drive26327E2E-FDB0-4934-8F51-16BFDB8B89DF,file.filename=bbai-sd.img,discard=unmap,detect-zeroes=unmap \
    -netdev user,id=net0 -device pcnet,netdev=net0 \
    -serial stdio \
    -vga std \
    -name JavaOS
