CLANG ?= clang-14
LINKER ?= ld.lld-14
OBJCOPY ?= llvm-objcopy-14
PICOLIBC ?= /usr/lib/picolibc/aarch64-linux-gnu
PICOLIBC_SOURCE ?= /usr/src/picolibc-1.7.4
BUILD_DIR ?= build

GUEST_FLAGS = --target=aarch64-none-elf -ffreestanding -mgeneral-regs-only
GUEST_CFLAGS = $(GUEST_FLAGS) -Os -ffunction-sections -fdata-sections -isystem "$(PICOLIBC)/include"
TINYSTDIO = $(PICOLIBC_SOURCE)/newlib/libc/tinystdio
OBJECTS = $(addprefix $(BUILD_DIR)/,start.o main.o picolibc_printf.o picolibc_vfiprintf.o)

all: $(BUILD_DIR)/printf.bin

$(BUILD_DIR):
	mkdir -p "$@"

$(BUILD_DIR)/main.o: main.c | $(BUILD_DIR)
	$(CLANG) $(GUEST_CFLAGS) -c "$<" -o "$@"

$(BUILD_DIR)/start.o: start.S | $(BUILD_DIR)
	$(CLANG) $(GUEST_FLAGS) -c "$<" -o "$@"

$(BUILD_DIR)/picolibc_printf.o: $(TINYSTDIO)/printf.c | $(BUILD_DIR)
	$(CLANG) $(GUEST_CFLAGS) -c "$<" -o "$@"

$(BUILD_DIR)/picolibc_vfiprintf.o: $(TINYSTDIO)/vfiprintf.c $(TINYSTDIO)/vfprintf.c | $(BUILD_DIR)
	$(CLANG) $(GUEST_CFLAGS) -c "$<" -o "$@"

$(BUILD_DIR)/printf.elf: $(OBJECTS) link.ld
	$(LINKER) --gc-sections --defsym=vfprintf=__i_vfprintf -T link.ld $(OBJECTS) "$(PICOLIBC)/lib/libc.a" -o "$@"

$(BUILD_DIR)/printf.bin: $(BUILD_DIR)/printf.elf
	$(OBJCOPY) -O binary "$<" "$@"

.PHONY: all
