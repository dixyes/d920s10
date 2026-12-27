POSIX_UEFI_PATH = posix-uefi
POSIX_DIR = $(POSIX_UEFI_PATH)/uefi
# Standard headers a freestanding build does not have; each one maps onto
# <uefi.h>, which is the interface the tools actually use
SHIMS_PATH = $(POSIX_DIR)/freestanding
UACPI_PATH = uACPI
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
	-O3 -ffast-math \
	-fno-stack-protector \
	-fomit-frame-pointer

LINT_CFLAGS = \
	-Wall

INCLUDES = \
	-I. \
	-I$(POSIX_DIR) \
	-I$(SHIMS_PATH) \
	-I$(UACPI_PATH)/include

CFLAGS = $(PLATFORM_CFLAGS) $(OPTIMIZE_CFLAGS) $(LINT_CFLAGS) $(INCLUDES) $(UACPI_DEFS)

HOST_CFLAGS = \
	-Wall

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
# that came out empty at parse time is a prerequisite nothing can build
POSIX_SRCS = $(POSIX_DIR)/ctype.c $(POSIX_DIR)/dirent.c $(POSIX_DIR)/printf.c \
	$(POSIX_DIR)/qsort.c $(POSIX_DIR)/stat.c $(POSIX_DIR)/stdio.c \
	$(POSIX_DIR)/stdlib.c $(POSIX_DIR)/string.c $(POSIX_DIR)/time.c \
	$(POSIX_DIR)/unistd.c
POSIX_CRT = $(POSIX_DIR)/crt_aarch64.o
POSIX_OBJS = $(POSIX_SRCS:.c=.o)
POSIX_LIB = $(POSIX_UEFI_PATH)/libuefi.a
POSIX_DEPS = $(POSIX_CRT) $(POSIX_LIB)

POSIX_CFLAGS = $(PLATFORM_CFLAGS) $(OPTIMIZE_CFLAGS) $(LINT_CFLAGS) \
	-Wno-builtin-requires-header -Wno-incompatible-library-redeclaration \
	-I. -I$(POSIX_DIR) -I$(SHIMS_PATH)

.PHONY: all
all: posix-uefi uacpi tablesfix.efi readnor.efi

ifeq ($(wildcard $(POSIX_DIR)/uefi.h),)
$(POSIX_DEPS):
	@echo "Error: posix-uefi not found. Run: git submodule update --init --recursive" >&2
	@exit 1
else
.PHONY: posix-uefi
posix-uefi: $(POSIX_DEPS)
	@:

$(POSIX_CRT) $(POSIX_OBJS): %.o: %.c $(POSIX_DIR)/uefi.h
	$(CC) $(POSIX_CFLAGS) -c $< -o $@

$(POSIX_LIB): $(POSIX_OBJS)
	rm -f $@
	$(AR) rcs $@ $(POSIX_OBJS)
endif

.PHONY: posix-uefi-clean
posix-uefi-clean:
	rm -f $(POSIX_OBJS) $(POSIX_LIB) $(POSIX_CRT)

UACPI_OBJS = \
	$(UACPI_PATH)/source/tables.o \
	$(UACPI_PATH)/source/uacpi.o \
	$(UACPI_PATH)/source/utilities.o \
	$(UACPI_PATH)/source/shareable.o \
	$(UACPI_PATH)/source/interpreter.o \
	$(UACPI_PATH)/source/opcodes.o \
	$(UACPI_PATH)/source/namespace.o \
	$(UACPI_PATH)/source/types.o \
	$(UACPI_PATH)/source/stdlib.o \
	$(UACPI_PATH)/source/opregion.o \
	$(UACPI_PATH)/source/default_handlers.o \
	$(UACPI_PATH)/source/osi.o \
	$(UACPI_PATH)/source/io.o \
	$(UACPI_PATH)/source/notify.o \
	$(UACPI_PATH)/source/sleep.o \
	$(UACPI_PATH)/source/registers.o \
	$(UACPI_PATH)/source/resources.o \
	$(UACPI_PATH)/source/mutex.o \
	$(UACPI_PATH)/source/event.o

UACPI_DEFS = \
	-DUACPI_REDUCED_HARDWARE \
	-DUACPI_KERNEL_INITIALIZATION

.PHONY: uacpi
uacpi:
	if [ ! -d "${UACPI_PATH}" ]; then \
		echo "Error: uacpi directory not found! Please clone submodules first." >&2; \
		echo "    git submodule update --init --recursive" >&2; \
		exit 1; \
	fi
	$(MAKE) $(UACPI_OBJS)

$(UACPI_PATH)/source/%.o: $(UACPI_PATH)/source/%.c uacpi_platform.h
	$(CC) $(UACPI_DEFS) $(CFLAGS) -c $< -o $@

%.o: %.c definitions.h
	$(CC) $(UACPI_DEFS) $(CFLAGS) -c $< -o $@

.PHONY: uacpi-clean
uacpi-clean:
	rm -f $(UACPI_OBJS)

licenses.c: LICENSE $(POSIX_UEFI_PATH)/LICENSE $(UACPI_PATH)/LICENSE tlsf.h gen_licenses.py
	python3 gen_licenses.py $@

tablesfix.efi: tablesfix.o dsdt_fix.o hob.o aml.o uacpi_kernel.o tlsf.o licenses.o $(POSIX_CRT) $(UACPI_OBJS) | posix-uefi
	$(CC) $(LDFLAGS) $^ $(POSIX_LIB) -o $@

readnor.efi: readnor.o $(POSIX_CRT) | posix-uefi
	$(CC) $(LDFLAGS) $^ $(POSIX_LIB) -o $@

patch_bl: patch_bl.c
	$(HOST_CC) $(HOST_CFLAGS) -o $@ $<

.PHONY: clean
clean: posix-uefi-clean uacpi-clean
	rm -f *.o *.efi patch_bl licenses.c
