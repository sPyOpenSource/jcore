CC = clang --target=arm-none-eabi
ARMGNU_OBJCOPY = /Users/xuyi/opt/arm-gnu-toolchain-15.2.rel1-darwin-arm64-aarch64-none-elf/bin/aarch64-none-elf-objcopy

AFLAGS = -marm -mcpu=cortex-a15 -mfpu=neon -mfloat-abi=hard
LDFLAGS = -nostartfiles -nostdlib -fuse-ld=lld

JCORE_WARN = -Wall -Wno-deprecated-non-prototype -Wno-visibility -Wno-unused-variable -Wno-implicit-function-declaration -Wno-int-conversion -Wno-unused-function -Wno-shift-count-overflow
JCORE_CFLAGS = $(JCORE_WARN) -O2 -nostdlib -ffreestanding -marm -mabi=aapcs -mcpu=cortex-a15 -mno-unaligned-access \
               -DKERNEL -DUSE_LIB_INDEX -DTIMER_HZ=10 -DCPU_MHZ=1000 -Isrc/jcore/includes -Isrc/includes -Isrc -I.
JCORE_AFLAGS = $(AFLAGS) -DKERNEL -DTIMER_HZ=10 -DCPU_MHZ=1000 -Isrc/jcore/includes -I. -DASSEMBLER

MODEL_DIR = models

.PHONY: all qemu sdcard clean run model-260K

# kernel-jcore.* is the BeagleBone AI kernel; kernel-qemu.elf is for "make run".
# They need different UART/GIC/load addresses, so never share objects.
all: kernel-jcore.bin
qemu: kernel-qemu.elf

# === jcore kernel ===

JCORE_SRCS = \
	src/asm/start.S \
	src/asm/switch_asm.S \
	src/serial.c \
	src/gic.c \
	src/timer.c \
	src/exception.c \
	src/main.c \
	src/drivers/prcm.c \
	src/drivers/pinmux.c \
	src/drivers/mmc2.c \
	src/drivers/ram_blk.c \
	src/drivers/dss.c \
	src/drivers/hdmi.c \
	src/minirun.c \
	src/sched.c \
	src/jcore/minic.c \
	src/jcore/load.c \
	src/jcore/loader_support.c \
	src/llama2.c \
	src/llm.c \
	src/led_debug.c \
	src/console.c \
	src/aeabi.c \
	src/fs/fat32.c \
	src/fs/vfs.c \
	src/fs/fat32_vfs.c \
	src/run_model.c

JCORE_OBJS = $(patsubst src/%,%.o,$(JCORE_SRCS)) model_bin.S.o model_safetensors.S.o
BBAI_OBJS  = $(addprefix build/bbai/,$(JCORE_OBJS))
QEMU_OBJS  = $(addprefix build/qemu/,$(JCORE_OBJS))

$(BBAI_OBJS) $(QEMU_OBJS): Makefile

build/bbai/%.c.o: src/%.c
	@mkdir -p $(@D)
	$(CC) $(JCORE_CFLAGS) -MMD -MP -c $< -o $@

build/qemu/%.c.o: src/%.c
	@mkdir -p $(@D)
	$(CC) $(JCORE_CFLAGS) -DQEMU -MMD -MP -c $< -o $@

build/bbai/%.S.o: src/%.S
	@mkdir -p $(@D)
	$(CC) -c $(JCORE_AFLAGS) $< -o $@

build/qemu/%.S.o: src/%.S
	@mkdir -p $(@D)
	$(CC) -c $(JCORE_AFLAGS) $< -o $@

build/bbai/model_bin.S.o build/qemu/model_bin.S.o: model_bin.S model.bin
	@mkdir -p $(@D)
	$(CC) -c $(JCORE_AFLAGS) $< -o $@

# run_model weights: a safetensors file (F32, MLX layout), linked as is.
# Put your own at models/model.safetensors; without one, it is made
# from models/model.json.
MODEL_ST = $(MODEL_DIR)/model.safetensors

$(MODEL_DIR)/model.safetensors: | tools/json_to_safetensors.py
	python3 tools/json_to_safetensors.py $(MODEL_DIR)/model.json $@ $(MODEL_DIR)/config.json

# .data, not .rodata: the loader may slide the tensor data onto a
# 4-byte boundary in place (MLX does not pad the header).
model_safetensors.S: Makefile
	@echo '	.section .data' > $@
	@echo '	.balign 16' >> $@
	@echo '	.global _binary_model_safetensors_start' >> $@
	@echo '	.global _binary_model_safetensors_end' >> $@
	@echo '_binary_model_safetensors_start:' >> $@
	@echo '	.incbin "$(MODEL_ST)"' >> $@
	@echo '_binary_model_safetensors_end:' >> $@

build/bbai/model_safetensors.S.o build/qemu/model_safetensors.S.o: model_safetensors.S $(MODEL_ST)
	@mkdir -p $(@D)
	$(CC) -c $(JCORE_AFLAGS) $< -o $@

-include $(patsubst %.o,%.d,$(BBAI_OBJS) $(QEMU_OBJS))

kernel-jcore.elf: $(BBAI_OBJS) linker-jcore.ld
	$(CC) $(LDFLAGS) -Wl,-T,linker-jcore.ld $(BBAI_OBJS) -o $@

kernel-qemu.elf: $(QEMU_OBJS) linker-qemu.ld
	$(CC) $(LDFLAGS) -Wl,-T,linker-qemu.ld $(QEMU_OBJS) -o $@

kernel-jcore.bin: kernel-jcore.elf
	$(ARMGNU_OBJCOPY) -O binary $< $@

# === BeagleBone AI SD card image ===

SDCARD_IMG = build/bbai/sdcard.img

sdcard: $(SDCARD_IMG)

$(SDCARD_IMG): kernel-jcore.bin scripts/mksd-beaglebone.py scripts/beaglebone-sdcard-config.json
	python3 scripts/mksd-beaglebone.py scripts/beaglebone-sdcard-config.json

# === QEMU ===

FAT32_IMG = models/fat32-test.img
ZERO_JLL ?= ../jxcore/Compiler/app/isodir/code/zero.jll
JDK_JLL  ?= ../jxcore/Compiler/app/isodir/code/jdk.jll
JLL_IMAGE = build/qemu/jlls.bin

$(JLL_IMAGE): scripts/mk-jll-image.py $(ZERO_JLL) $(JDK_JLL)
	@mkdir -p $(@D)
	python3 scripts/mk-jll-image.py $@ zero.jll $(ZERO_JLL) jdk.jll $(JDK_JLL)

run: kernel-qemu.elf $(FAT32_IMG) $(JLL_IMAGE)
	qemu-system-arm -M virt -cpu cortex-a15 -m 512M -nographic \
		-device loader,file=$(FAT32_IMG),addr=0x45000000,force-raw=on \
		-device loader,file=$(JLL_IMAGE),addr=0x48000000,force-raw=on \
		-kernel $<

# === Model embedding ===

model.bin: $(MODEL_DIR)/stories260K.bin
	cp $< $@

model_bin.S: model.bin
	@echo '	.section .data' > $@
	@echo '	.balign 16' >> $@
	@echo '	.global _binary_model_bin_start' >> $@
	@echo '	.global _binary_model_bin_end' >> $@
	@echo '_binary_model_bin_start:' >> $@
	@echo '	.incbin "model.bin"' >> $@
	@echo '_binary_model_bin_end:' >> $@

# === Bootstrap ===

$(MODEL_DIR)/stories260K.bin:
	mkdir -p $(MODEL_DIR)
	curl -L -o $@ $(MODEL_260K_URL)

model-260K: $(MODEL_DIR)/stories260K.bin

# === Clean ===

clean:
	rm -f *.o *.elf *.bin model_bin.S model_kernel.bin model_kernel_bin.S model_safetensors.S
	rm -rf build/bbai build/qemu

MODEL_260K_URL = https://huggingface.co/karpathy/tinyllamas/resolve/main/stories260K/stories260K.bin
