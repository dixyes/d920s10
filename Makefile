BUILD_DIR = build
EFI_BUILD_DIR = $(BUILD_DIR)/efi
GEN_DIR = $(BUILD_DIR)/gen

THIRD_PARTY_DIR = third_party
POSIX_UEFI_PATH = $(THIRD_PARTY_DIR)/posix-uefi
POSIX_DIR = $(POSIX_UEFI_PATH)/uefi
# Standard headers a freestanding build does not have; each one maps onto
# <uefi.h>, which is the interface the tools actually use
SHIMS_PATH = $(POSIX_DIR)/freestanding
UACPI_PATH = $(THIRD_PARTY_DIR)/uACPI
TLSF_PATH = $(THIRD_PARTY_DIR)/tlsf

CC = clang
AR = llvm-ar
HOST_CC = clang

PLATFORM_CFLAGS = \
	-target arm64-unknown-windows \
	-ffreestanding \
	-fshort-wchar \
	-mno-red-zone \
	-Wframe-larger-than=8192

OPTIMIZE_CFLAGS = \
	-O2 \
	-fno-stack-protector \
	-fomit-frame-pointer

LINT_CFLAGS = \
	-Wall

UACPI_DEFS = \
	-DUACPI_REDUCED_HARDWARE \
	-DUACPI_KERNEL_INITIALIZATION

INCLUDES = \
	-I. \
	-I$(POSIX_DIR) \
	-I$(SHIMS_PATH) \
	-I$(UACPI_PATH)/include \
	-I$(TLSF_PATH)

CFLAGS = $(PLATFORM_CFLAGS) $(OPTIMIZE_CFLAGS) $(LINT_CFLAGS) $(INCLUDES) $(UACPI_DEFS)

HOST_CFLAGS = \
	-std=c11 \
	-Wall \
	-Wextra \
	-Werror

PLATFORM_LDFLAGS = \
	-target arm64-unknown-windows \
	-nostdlib \
	'-Wl,-entry:uefi_init' \
	'-Wl,-subsystem:efi_application' \
	-fuse-ld=lld-link

LDFLAGS = $(PLATFORM_LDFLAGS) -Wl,-DEBUG -Wl,-stack:262144

# The fork keeps its sources in $(POSIX_UEFI_PATH)/uefi. Its own makefile is
# not asked to build us a library: that one detects the host's architecture and
# include paths, and the host's <stdint.h> making uintptr_t 32 bits wide stops
# the build at uefi.h's first static assert. Everything is compiled here, with
# the flags the tools get, and only the sources this target can use.
#
# Every list is written out rather than wildcarded, because the rules a missing
# submodule needs have to be declared before anything uses them: a wildcard
# that came out empty at parse time is a prerequisite nothing can build.
POSIX_MODS = ctype dirent printf qsort stat stdio stdlib string time unistd
POSIX_OBJS = $(addprefix $(EFI_BUILD_DIR)/posix-uefi/,$(addsuffix .o,$(POSIX_MODS)))
POSIX_CRT = $(EFI_BUILD_DIR)/posix-uefi/crt_aarch64.o
POSIX_LIB = $(EFI_BUILD_DIR)/posix-uefi/libuefi.a
POSIX_DEPS = $(POSIX_CRT) $(POSIX_LIB)

POSIX_CFLAGS = $(PLATFORM_CFLAGS) $(OPTIMIZE_CFLAGS) $(LINT_CFLAGS) \
	-Wno-builtin-requires-header -Wno-incompatible-library-redeclaration \
	-I. -I$(POSIX_DIR) -I$(SHIMS_PATH)

UACPI_MODS = \
	tables uacpi utilities shareable interpreter opcodes namespace types \
	stdlib opregion default_handlers osi io notify sleep registers \
	resources mutex event
UACPI_OBJS = $(addprefix $(EFI_BUILD_DIR)/uACPI/,$(addsuffix .o,$(UACPI_MODS)))

TLSF_OBJ = $(EFI_BUILD_DIR)/tlsf/tlsf.o
LICENSES_SRC = $(GEN_DIR)/licenses.c
LICENSES_OBJ = $(EFI_BUILD_DIR)/gen/licenses.o

TABLESFIX_MODS = tablesfix dsdt_fix hob aml uacpi_kernel
TABLESFIX_OBJS = $(addprefix $(EFI_BUILD_DIR)/app/,$(addsuffix .o,$(TABLESFIX_MODS)))
READNOR_OBJ = $(EFI_BUILD_DIR)/app/readnor.o

.PHONY: all posix-uefi uacpi check-patch-bl-uefi clean
all: tablesfix.efi readnor.efi

ifeq ($(wildcard $(POSIX_DIR)/uefi.h),)
$(POSIX_DEPS):
	@echo "Error: posix-uefi not found. Run: git submodule update --init --recursive" >&2
	@exit 1
else
posix-uefi: $(POSIX_DEPS)
	@:

$(POSIX_CRT): $(POSIX_DIR)/crt_aarch64.c $(POSIX_DIR)/uefi.h
	@mkdir -p $(dir $@)
	$(CC) $(POSIX_CFLAGS) -c $< -o $@

$(EFI_BUILD_DIR)/posix-uefi/%.o: $(POSIX_DIR)/%.c $(POSIX_DIR)/uefi.h
	@mkdir -p $(dir $@)
	$(CC) $(POSIX_CFLAGS) -c $< -o $@

$(POSIX_LIB): $(POSIX_OBJS)
	@mkdir -p $(dir $@)
	rm -f $@
	$(AR) rcs $@ $(POSIX_OBJS)
endif

ifeq ($(wildcard $(UACPI_PATH)/include/uacpi/uacpi.h),)
$(UACPI_OBJS):
	@echo "Error: uACPI not found. Run: git submodule update --init --recursive" >&2
	@exit 1
else
uacpi: $(UACPI_OBJS)
	@:

$(EFI_BUILD_DIR)/uACPI/%.o: $(UACPI_PATH)/source/%.c uacpi_types.h $(POSIX_DIR)/uefi.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@
endif

$(TLSF_OBJ): $(TLSF_PATH)/tlsf.c $(TLSF_PATH)/tlsf.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(LICENSES_SRC): LICENSE $(POSIX_UEFI_PATH)/LICENSE $(UACPI_PATH)/LICENSE $(TLSF_PATH)/tlsf.h tools/gen_licenses.py
	python3 tools/gen_licenses.py $@

$(LICENSES_OBJ): $(LICENSES_SRC) definitions.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(EFI_BUILD_DIR)/app/%.o: %.c definitions.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

tablesfix.efi: $(TABLESFIX_OBJS) $(TLSF_OBJ) $(LICENSES_OBJ) $(POSIX_CRT) $(UACPI_OBJS) $(POSIX_LIB)
	$(CC) $(LDFLAGS) $(TABLESFIX_OBJS) $(TLSF_OBJ) $(LICENSES_OBJ) $(POSIX_CRT) $(UACPI_OBJS) $(POSIX_LIB) -o $@

readnor.efi: $(READNOR_OBJ) $(POSIX_CRT) $(POSIX_LIB)
	$(CC) $(LDFLAGS) $(READNOR_OBJ) $(POSIX_CRT) $(POSIX_LIB) -o $@

patch_bl: patch_bl.c
	$(HOST_CC) $(HOST_CFLAGS) -o $@ $<

check-patch-bl-uefi: patch_bl.c definitions.h $(POSIX_DIR)/uefi.h
	$(CC) $(CFLAGS) -DIN_UEFI -Wextra -Werror -fsyntax-only $<

clean:
	rm -rf $(BUILD_DIR) *.o *.efi *.pdb patch_bl licenses.c
