CLANG ?= clang-14
LINKER ?= ld.lld-14
OBJCOPY ?= llvm-objcopy-14
PICOLIBC ?= /usr/lib/picolibc/aarch64-linux-gnu
PICOLIBC_SOURCE ?= /usr/src/picolibc-1.7.4
BUILD_DIR ?= build

GUEST_FLAGS = --target=aarch64-none-elf -ffreestanding -mgeneral-regs-only
GUEST_CFLAGS = $(GUEST_FLAGS) -Os -ffunction-sections -fdata-sections -isystem "$(PICOLIBC)/include"
TINYSTDIO = $(PICOLIBC_SOURCE)/newlib/libc/tinystdio
PICOLIBC_OBJECTS = $(addprefix $(BUILD_DIR)/,picolibc_printf.o picolibc_vfiprintf.o)

all: $(BUILD_DIR)/printf.bin

el0: $(BUILD_DIR)/printf_el0.bin

$(BUILD_DIR):
	mkdir -p "$@"

$(BUILD_DIR)/main.o: main.c | $(BUILD_DIR)
	$(CLANG) $(GUEST_CFLAGS) -c "$<" -o "$@"

$(BUILD_DIR)/start.o: start.S | $(BUILD_DIR)
	$(CLANG) $(GUEST_FLAGS) -c "$<" -o "$@"

$(BUILD_DIR)/main_el0.o: main.c | $(BUILD_DIR)
	$(CLANG) $(GUEST_CFLAGS) -DEL0_SVC_DEMO -c "$<" -o "$@"

$(BUILD_DIR)/start_el0.o: start.S | $(BUILD_DIR)
	$(CLANG) $(GUEST_FLAGS) -DEL0_SVC_DEMO -c "$<" -o "$@"

$(BUILD_DIR)/picolibc_printf.o: $(TINYSTDIO)/printf.c | $(BUILD_DIR)
	$(CLANG) $(GUEST_CFLAGS) -c "$<" -o "$@"

$(BUILD_DIR)/picolibc_vfiprintf.o: $(TINYSTDIO)/vfiprintf.c $(TINYSTDIO)/vfprintf.c | $(BUILD_DIR)
	$(CLANG) $(GUEST_CFLAGS) -c "$<" -o "$@"

$(BUILD_DIR)/printf.elf: $(addprefix $(BUILD_DIR)/,start.o main.o) $(PICOLIBC_OBJECTS) link.ld
$(BUILD_DIR)/printf_el0.elf: $(addprefix $(BUILD_DIR)/,start_el0.o main_el0.o) $(PICOLIBC_OBJECTS) link.ld

$(BUILD_DIR)/printf.elf $(BUILD_DIR)/printf_el0.elf:
	$(LINKER) --gc-sections --defsym=vfprintf=__i_vfprintf -T link.ld $(filter %.o,$^) "$(PICOLIBC)/lib/libc.a" -o "$@"

$(BUILD_DIR)/%.bin: $(BUILD_DIR)/%.elf
	$(OBJCOPY) -O binary "$<" "$@"

.PHONY: all el0
