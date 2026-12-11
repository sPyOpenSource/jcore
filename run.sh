#building the iso file
mkdir -p Compiler/app/isodir/boot/grub
make
strip jxcore ; cp jxcore Compiler/app/isodir/jxcore
cd Compiler
#ant clean run
cd app/isodir
#zip -0 uncompressed.zip *.jll
#cat uncompressed.zip | gzip --fast -c > ../code.zip
#cd ../..

# Build a dual-boot ISO with matching BIOS and UEFI GRUB modules. The checked-in
# x86_64-efi modules are older than the installed x86_64-elf GRUB, so generate a
# fresh EFI image (and use its matching modules) in a staging tree first.
GRUB_LIB="$(brew --prefix x86_64-elf-grub)/lib/x86_64-elf/grub"
STAGE="$(mktemp -d)"
# CWD is Compiler/app/isodir here; copy the whole tree into the staging dir.
cp -R . "$STAGE/isodir"
# Refresh the EFI modules BEFORE grub-mkrescue runs (it needs them to build the
# EFI boot image /efi.img inside efi-only.iso).
rm -rf "$STAGE/isodir/boot/grub/x86_64-efi"
cp -R "$GRUB_LIB/x86_64-efi" "$STAGE/isodir/boot/grub/"
x86_64-elf-grub-mkrescue -o "$STAGE/efi-only.iso" "$STAGE/isodir"
xorriso -indev "$STAGE/efi-only.iso" -osirrox on -extract /efi.img "$STAGE/isodir/efi.img"
xorriso -as mkisofs -V ISOIMAGE -o ../MyOS.iso \
    -b boot/grub/i386-pc/eltorito.img -no-emul-boot -boot-load-size 4 -boot-info-table \
    -eltorito-alt-boot -e efi.img -no-emul-boot "$STAGE/isodir"
rm -rf "$STAGE"

#run it in qemu
# NOTE: the kernel sizes its heap from the multiboot memory map; QEMU's default
# of 128MB RAM is not enough and the kernel dies in an assertion loop (black screen).
# NOTE: -boot d, because the kernel itself lives on the ISO while disk.img only
# holds the data partition.
# NOTE: -nic model=pcnet, because the network stack only has a driver for AMD
# PCnet (PCI 1022:2000); QEMU's default card is an Intel e1000.
qemu-system-x86_64 -m 1024 -smp 2 -device qemu-xhci,id=xhci \
                    -drive if=none,id=usbstick,format=raw,file=/Users/xuyi/Downloads/bbai-sd.img,format=raw \
                    -device usb-ehci,id=ehci \
                    -device usb-storage,bus=ehci.0,drive=usbstick \
                    -cdrom ../MyOS.iso -boot d -nic user,model=pcnet -serial stdio
