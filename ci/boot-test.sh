#!/bin/sh
# Boot test: start the kernel in QEMU with the Java code it belongs to and
# check how far it gets.
#
# The Java code (code.zip) is taken from the Compiler submodule's commit
# (app/isodir/code.zip in sPyOpenSource/compiler) and checked against the
# git blob id of that commit.  The ISO is made with grub-mkrescue; the USB
# stick is an empty FAT16 partition.  QEMU runs with the devices of run.sh.
#
# Usage: ci/boot-test.sh bios|uefi [timeout in seconds]
#   uefi: OVMF.bin from this repository (as run.sh); passes when the
#         webserver waits for connections ("Network: accept() called", or
#         "HttpsServer: ready on port" since the HTTPS server).
#   bios: SeaBIOS; passes when both CPUs have booted, the network has an
#         IP address and init has finished.  (The webserver is not
#         required: with SeaBIOS the USB ports stay with the EHCI
#         controller, which the Java code skips, so the USB stick is not
#         seen.)
# Needs: qemu-system-x86_64, grub-mkrescue (i386-pc and x86_64-efi modules),
# xorriso, mtools, mkfs.fat, sfdisk, curl, git.  Run after "make jxcore".
set -e
cd "$(dirname "$0")/.."
mode=${1:?bios or uefi}
limit=${2:-600}
work=build/boot-test
log=$work/serial-$mode.log
mkdir -p $work/isodir/boot/grub

# 1. The Java code of the Compiler submodule's commit
commit=$(git ls-tree HEAD Compiler | awk '{print $3}')
if [ ! -f $work/code-$commit.zip ]; then
    curl -sSfL --retry 5 -o $work/code.download \
        "https://raw.githubusercontent.com/sPyOpenSource/compiler/$commit/app/isodir/code.zip"
    auth=
    if [ -n "$GITHUB_TOKEN" ]; then
        auth="Authorization: Bearer $GITHUB_TOKEN"
    fi
    blob=$(curl -sSfL --retry 5 ${auth:+-H "$auth"} \
        "https://api.github.com/repos/sPyOpenSource/compiler/contents/app/isodir?ref=$commit" |
        grep -A3 '"name": "code.zip"' | sed -n 's/.*"sha": "\([0-9a-f]*\)".*/\1/p')
    if [ -z "$blob" ] || [ "$(git hash-object $work/code.download)" != "$blob" ]; then
        echo "code.zip does not match the Compiler commit $commit"
        exit 1
    fi
    mv $work/code.download $work/code-$commit.zip
fi

# 2. Bootable ISO (BIOS and UEFI) with this kernel
cp jxcore $work/isodir/jxcore
cp $work/code-$commit.zip $work/isodir/code.zip
# As Compiler/app/isodir/boot/grub/grub.cfg: under UEFI the kernel needs
# GRUB's framebuffer, as there is no BIOS for VESA calls.
cat > $work/isodir/boot/grub/grub.cfg <<'EOF'
if [ "${grub_platform}" = "efi" ]; then
    insmod efi_gop
    set gfxmode=1024x768x32
    set gfxpayload=keep
    terminal_output gfxterm
fi
set timeout=0
set default=0
menuentry "jxcore" {
   multiboot2 /jxcore
   module2 /code.zip
}
EOF
grub-mkrescue -o $work/jxcore.iso $work/isodir >$work/grub-mkrescue.log 2>&1

# 3. USB stick: one FAT16 partition at 1 MiB
stick=$work/stick.img
rm -f $stick
dd if=/dev/zero of=$stick bs=1M count=64 status=none
echo 'start=2048, type=0e' | sfdisk -q $stick
mkfs.fat -F 16 -n JXCORE --offset 2048 $stick >/dev/null

# 4. Boot
firmware=
if [ "$mode" = uefi ]; then
    firmware="-bios OVMF.bin"
fi
rm -f $log
qemu-system-x86_64 $firmware -cdrom $work/jxcore.iso -boot order=dc -machine pc -m 2G -smp ${SMP:-2} \
    -usb -device usb-tablet,bus=usb-bus.0 \
    -device ich9-usb-ehci1,id=usb-controller-0 \
    -device ich9-usb-uhci1,masterbus=usb-controller-0.0,firstport=0,multifunction=on \
    -device ich9-usb-uhci2,masterbus=usb-controller-0.0,firstport=2,multifunction=on \
    -device ich9-usb-uhci3,masterbus=usb-controller-0.0,firstport=4,multifunction=on \
    -device usb-storage,drive=stick,removable=true \
    -drive if=none,media=disk,id=stick,file=$stick,format=raw \
    -netdev user,id=net0 -device pcnet,netdev=net0 \
    -display none -monitor none -no-reboot -serial file:$log &
qemu=$!

result=timeout
waited=0
while [ $waited -lt $limit ]; do
    sleep 5
    waited=$((waited + 5))
    if [ "$mode" = uefi ] && grep -aqE 'Network: accept\(\) called|HttpsServer: ready on port' $log 2>/dev/null; then
        result=ok
        break
    fi
    if [ "$mode" = bios ] && grep -aq 'Init finished' $log 2>/dev/null &&
       grep -aq 'IP address: ' $log && grep -aq 'CPU #1 has booted' $log; then
        result=ok
        break
    fi
    if ! kill -0 $qemu 2>/dev/null; then
        result=stopped     # -no-reboot: the guest reset or shut down
        break
    fi
done
kill $qemu 2>/dev/null || true
wait $qemu 2>/dev/null || true

# 5. Verdict
cpus=$(grep -ac 'CPU #1 has booted' $log || true)
echo "boot test ($mode): $result after ${waited}s; second CPU booted: $cpus"
if [ -n "$GITHUB_STEP_SUMMARY" ]; then
    echo "### Boot test ($mode): $result after ${waited}s" >> "$GITHUB_STEP_SUMMARY"
fi
if [ "$result" != ok ]; then
    echo "--- last lines of the serial output ($log) ---"
    tr -d '\r' < $log | tail -40
    exit 1
fi
