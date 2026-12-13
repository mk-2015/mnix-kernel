BUILD_DIR := build
ISO_DIR   := $(BUILD_DIR)/iso
KERNEL    := $(BUILD_DIR)/mnix.elf
ISO       := $(BUILD_DIR)/mnix.iso
LIMINE_DIR ?= boot/limine

ACPICA_DIR    := third_party/acpica
ACPICA_INC    := $(ACPICA_DIR)/source/include
SYS_INC       := $(shell $(CC) -print-file-name=include)
SHIM_INC      := kernel/include/psox

ACPICA_CFLAGS := -ffreestanding -nostdinc -fno-stack-protector -fno-pic -fno-pie \
                 -m64 -mno-red-zone -mcmodel=kernel -Wno-implicit-function-declaration \
                 -mno-sse -mno-mmx -mno-sse2 -O2 \
                 -D__mnix__ -DACPI_MACHINE_WIDTH=64 -Wno-unused-function -Wno-unused-parameter \
                 -isystem $(SYS_INC) -I $(SHIM_INC) -I $(ACPICA_INC) -I kernel/include -w
ARCH      := x86_64
HOST_ARCH := $(shell uname -m)

ifeq ($(HOST_ARCH),x86_64)
CC := gcc
else
CC := x86_64-elf-gcc
endif

AS := $(CC)
LD := $(CC)

CFLAGS += -ffreestanding -fno-stack-protector -fno-pic -fno-pie \
          -m64 -mno-red-zone -mcmodel=kernel \
          -mno-sse -mno-mmx -mno-sse2 -Wall -Wextra -O2 \
		  -DNO__DEBUG__ -Wno-unused-parameter -Wno-unused-function
		  
ASFLAGS := -c -m64 -Wa,--64

LDFLAGS := -T linker.ld -nostdlib -no-pie -Wl,-static \
           -Wl,--build-id=none

C_SRC := $(shell find kernel -name '*.c')
ASM_SRC := $(shell find kernel -name '*.S')

OBJ := $(patsubst kernel/%.c,$(BUILD_DIR)/%.c.o,$(C_SRC))
OBJ += $(patsubst kernel/%.S,$(BUILD_DIR)/%.S.o,$(ASM_SRC))

ACPICA_DIRS := dispatcher events executer hardware namespace parser resources tables utilities
ACPICA_SRC  := $(foreach dir,$(ACPICA_DIRS),$(wildcard $(ACPICA_DIR)/source/components/$(dir)/*.c))
ACPICA_SRC  := $(filter-out %/rsdump.c %/rsdumpinfo.c,$(ACPICA_SRC))
ACPICA_OBJ  := $(patsubst $(ACPICA_DIR)/%.c,$(BUILD_DIR)/acpica/%.o,$(ACPICA_SRC))

OBJ           += $(ACPICA_OBJ)

.PHONY: all build iso qemu clean qemudeb

all: build

build: $(KERNEL)

$(BUILD_DIR)/%.c.o: kernel/%.c
	@mkdir -p $(dir $@)
	@echo "  [CC] $<"
	@$(CC) $(CFLAGS) -I kernel/include -I kernel/src -I $(ACPICA_INC) -c $< -o $@

$(BUILD_DIR)/%.S.o: kernel/%.S
	@mkdir -p $(dir $@)
	@echo "  [AS] $<"
	@$(AS) $(ASFLAGS) -I kernel/include -I kernel/src $< -o $@

$(BUILD_DIR)/acpica/%.o: $(ACPICA_DIR)/%.c
	@mkdir -p $(dir $@)
	@echo "  [CC-3RD] $<"
	@$(CC) $(ACPICA_CFLAGS) -I $(ACPICA_INC) -I kernel/include -c $< -o $@

$(KERNEL): $(OBJ) linker.ld
	@mkdir -p $(dir $@)
	@echo "  [LD] $@"
	@$(LD) $(LDFLAGS) $(OBJ) -o $@

iso: build
	@mkdir -p $(ISO_DIR)/boot
	cp $(KERNEL) $(ISO_DIR)/boot/mnix.elf
	cp limine.conf $(ISO_DIR)/boot/limine.conf
	cp $(LIMINE_DIR)/limine-bios-cd.bin \
	   $(LIMINE_DIR)/limine-uefi-cd.bin \
	   $(LIMINE_DIR)/limine-bios.sys \
	   $(ISO_DIR)/boot/
	xorriso -as mkisofs -b boot/limine-bios-cd.bin \
		-no-emul-boot -boot-load-size 4 -boot-info-table \
		--efi-boot boot/limine-uefi-cd.bin \
		-efi-boot-part --efi-boot-image \
		--protective-msdos-label $(ISO_DIR) -o $(ISO)
	limine bios-install $(ISO)
	@echo "ISO created: $(ISO)"

qemu: iso
	#qemu-system-x86_64 -cdrom $(ISO) -m 2G -serial stdio -display none -enable-kvm -cpu host -bios /usr/share/ovmf/OVMF.fd
	qemu-system-x86_64 -cdrom $(ISO) -m 2G -serial stdio -display none -bios /usr/share/ovmf/OVMF.fd

qemudeb: iso
	#qemu-system-x86_64 -cdrom $(ISO) -m 2G -serial stdio -no-reboot -d int,cpu_reset -enable-kvm -cpu host -bios /usr/share/ovmf/OVMF.fd
	qemu-system-x86_64 -cdrom $(ISO) -m 2G -serial stdio -no-reboot -d int,cpu_reset -bios /usr/share/ovmf/OVMF.fd

clean:
	rm -rf $(BUILD_DIR)