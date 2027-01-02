BUILD_DIR = build
EFI_BUILD_DIR = $(BUILD_DIR)/efi
GEN_DIR = $(BUILD_DIR)/gen
TEST_BUILD_DIR = $(BUILD_DIR)/test-aa64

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
TEST_CC = clang --target=aarch64-linux-gnu
QEMU_AA64 ?= qemu-aarch64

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

UACPI_DEFS = \
	-DUACPI_OVERRIDE_TYPES \
	-DUACPI_REDUCED_HARDWARE \
	-DUACPI_KERNEL_INITIALIZATION

COMMON_INCLUDES = \
	-Iinclude \
	-Isrc/acpi \
	-I$(UACPI_PATH)/include \
	-I$(TLSF_PATH)

UEFI_INCLUDES = \
	$(COMMON_INCLUDES) \
	-I$(POSIX_DIR) \
	-I$(SHIMS_PATH)

APP_CFLAGS = $(PLATFORM_CFLAGS) $(OPTIMIZE_CFLAGS) -std=c11 -Wall -Wextra -Werror -DIN_UEFI $(UEFI_INCLUDES) $(UACPI_DEFS)
THIRD_PARTY_CFLAGS = $(PLATFORM_CFLAGS) $(OPTIMIZE_CFLAGS) -Wall -DIN_UEFI $(UEFI_INCLUDES) $(UACPI_DEFS)

HOST_CFLAGS = \
	-std=c11 \
	-Wall \
	-Wextra \
	-Werror

TEST_CFLAGS = \
	-static \
	-DUNIT_TEST \
	-std=c11 \
	-O2 \
	-Wall \
	-Wextra \
	-Werror \
	-Iinclude \
	-Isrc/acpi \
	-Itests \
	-I$(UACPI_PATH)/include \
	-I$(TLSF_PATH) \
	$(UACPI_DEFS)

TEST_THIRD_PARTY_CFLAGS = \
	-static \
	-DUNIT_TEST \
	-O2 \
	-Wall \
	-Iinclude \
	-Isrc/acpi \
	-I$(UACPI_PATH)/include \
	-I$(TLSF_PATH) \
	$(UACPI_DEFS)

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

POSIX_CFLAGS = $(PLATFORM_CFLAGS) $(OPTIMIZE_CFLAGS) -Wall \
	-Wno-builtin-requires-header -Wno-incompatible-library-redeclaration \
	-I$(POSIX_DIR) -I$(SHIMS_PATH)

UACPI_MODS = \
	tables uacpi utilities shareable interpreter opcodes namespace types \
	stdlib opregion default_handlers osi io notify sleep registers \
	resources mutex event
UACPI_OBJS = $(addprefix $(EFI_BUILD_DIR)/uACPI/,$(addsuffix .o,$(UACPI_MODS)))

TLSF_OBJ = $(EFI_BUILD_DIR)/tlsf/tlsf.o
LICENSES_SRC = $(GEN_DIR)/licenses.c
LICENSES_OBJ = $(EFI_BUILD_DIR)/gen/licenses.o

ACPIFIX_SRCS = \
	src/common/cli.c \
	src/common/log.c \
	src/uefi/acpi.c \
	src/uefi/hob.c \
	src/uefi/smbios.c \
	src/uefi/memmap.c \
	src/acpi/aml.c \
	src/acpi/ssdt_builder.c \
	src/acpi/uacpi_kernel.c \
	src/core/context.c \
	src/core/pipeline.c \
	src/core/registry.c \
	src/core/chainload.c \
	src/core/main.c \
	src/fixes/fix_gop.c \
	src/fixes/fix_memmap.c \
	src/fixes/fix_hi1620_pcct.c \
	src/hi1620/pcct_fix.c \
	src/fixes/fix_hi1620_serial.c \
	src/fixes/fix_d3000_pcct.c \
	src/fixes/fix_d3000_dbg2.c \
	src/fixes/fix_d3000_tzcrt.c \
	src/fixes/fix_dsdt_missing_hid.c \
	src/fixes/fix_hi1620_ddrc.c \
	src/fixes/fix_hi1620_nic_subctrl.c \
	src/fixes/fix_ssdt_commit.c
ACPIFIX_OBJS = $(addprefix $(EFI_BUILD_DIR)/,$(ACPIFIX_SRCS:.c=.o))

HISISPI_SRCS = \
	tools/hi1620/hisispi.c \
	tools/hi1620/patch_bl.c \
	tools/hi1620/patch_ncl.c \
	src/common/cli.c \
	src/common/log.c
HISISPI_OBJS = $(addprefix $(EFI_BUILD_DIR)/,$(HISISPI_SRCS:.c=.o))

.PHONY: all posix-uefi uacpi check-patch-bl-uefi check-patch-ncl-uefi test clean
all: acpifix.efi hisispi.efi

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

$(EFI_BUILD_DIR)/uACPI/%.o: $(UACPI_PATH)/source/%.c src/acpi/uacpi_types.h $(POSIX_DIR)/uefi.h
	@mkdir -p $(dir $@)
	$(CC) $(THIRD_PARTY_CFLAGS) -c $< -o $@
endif

$(TLSF_OBJ): $(TLSF_PATH)/tlsf.c $(TLSF_PATH)/tlsf.h
	@mkdir -p $(dir $@)
	$(CC) $(THIRD_PARTY_CFLAGS) -c $< -o $@

$(LICENSES_SRC): LICENSE $(POSIX_UEFI_PATH)/LICENSE $(UACPI_PATH)/LICENSE $(TLSF_PATH)/tlsf.h tools/gen_licenses.py
	python3 tools/gen_licenses.py $@

$(LICENSES_OBJ): $(LICENSES_SRC) include/core/licenses.h $(POSIX_DIR)/uefi.h
	@mkdir -p $(dir $@)
	$(CC) $(APP_CFLAGS) -MMD -MP -c $< -o $@

$(EFI_BUILD_DIR)/src/%.o: src/%.c $(POSIX_DIR)/uefi.h
	@mkdir -p $(dir $@)
	$(CC) $(APP_CFLAGS) -MMD -MP -c $< -o $@

$(EFI_BUILD_DIR)/tools/%.o: tools/%.c $(POSIX_DIR)/uefi.h
	@mkdir -p $(dir $@)
	$(CC) $(APP_CFLAGS) -MMD -MP -c $< -o $@

-include $(sort $(ACPIFIX_OBJS:.o=.d) $(HISISPI_OBJS:.o=.d) $(LICENSES_OBJ:.o=.d))

acpifix.efi: $(ACPIFIX_OBJS) $(TLSF_OBJ) $(LICENSES_OBJ) $(POSIX_CRT) $(UACPI_OBJS) $(POSIX_LIB)
	$(CC) $(LDFLAGS) $(ACPIFIX_OBJS) $(TLSF_OBJ) $(LICENSES_OBJ) $(POSIX_CRT) $(UACPI_OBJS) $(POSIX_LIB) -o $@

hisispi.efi: $(HISISPI_OBJS) $(POSIX_CRT) $(POSIX_LIB)
	$(CC) $(LDFLAGS) $(HISISPI_OBJS) $(POSIX_CRT) $(POSIX_LIB) -o $@

patch_bl: tools/hi1620/patch_bl.c src/common/cli.c include/hi1620/patch_el3.h include/common/cli.h
	$(HOST_CC) $(HOST_CFLAGS) -Iinclude tools/hi1620/patch_bl.c src/common/cli.c -o $@

check-patch-bl-uefi: tools/hi1620/patch_bl.c include/hi1620/patch_el3.h include/uefi/uefi_env.h include/common/log.h $(POSIX_DIR)/uefi.h
	$(CC) $(APP_CFLAGS) -fsyntax-only $<

patch_ncl: tools/hi1620/patch_ncl.c src/common/cli.c include/hi1620/patch_ncl.h include/common/cli.h
	$(HOST_CC) $(HOST_CFLAGS) -Iinclude tools/hi1620/patch_ncl.c src/common/cli.c -o $@

check-patch-ncl-uefi: tools/hi1620/patch_ncl.c include/hi1620/patch_ncl.h include/uefi/uefi_env.h include/common/log.h $(POSIX_DIR)/uefi.h
	$(CC) $(APP_CFLAGS) -fsyntax-only $<

# ARM64 unit tests (executed under qemu-aarch64)
TEST_MOCK_OBJ = $(TEST_BUILD_DIR)/mock_uefi.o
TEST_TLSF_OBJ = $(TEST_BUILD_DIR)/tlsf/tlsf.o
TEST_UACPI_OBJS = $(addprefix $(TEST_BUILD_DIR)/uACPI/,$(addsuffix .o,$(UACPI_MODS)))
TEST_UACPI_LIB = $(TEST_BUILD_DIR)/libuacpi_test.a

TEST_BINS = \
	$(TEST_BUILD_DIR)/test_cli \
	$(TEST_BUILD_DIR)/test_aml \
	$(TEST_BUILD_DIR)/test_smbios \
	$(TEST_BUILD_DIR)/test_hob \
	$(TEST_BUILD_DIR)/test_pipeline \
	$(TEST_BUILD_DIR)/test_memmap \
	$(TEST_BUILD_DIR)/test_acpi_fixes \
	$(TEST_BUILD_DIR)/test_hi1620_pcct \
	$(TEST_BUILD_DIR)/test_d3000_fixes \
	$(TEST_BUILD_DIR)/test_dsdt_ssdt \
	$(TEST_BUILD_DIR)/test_patch_bl \
	$(TEST_BUILD_DIR)/test_patch_ncl \
	$(TEST_BUILD_DIR)/test_hisispi

$(TEST_BINS): $(wildcard include/*/*.h) $(wildcard src/acpi/*.h)

$(TEST_MOCK_OBJ): tests/mock_uefi.c tests/mock_uefi.h $(wildcard include/uefi/*.h)
	@mkdir -p $(dir $@)
	$(TEST_CC) $(TEST_CFLAGS) -c $< -o $@

$(TEST_TLSF_OBJ): $(TLSF_PATH)/tlsf.c $(TLSF_PATH)/tlsf.h
	@mkdir -p $(dir $@)
	$(TEST_CC) $(TEST_THIRD_PARTY_CFLAGS) -c $< -o $@

$(TEST_BUILD_DIR)/uACPI/%.o: $(UACPI_PATH)/source/%.c src/acpi/uacpi_types.h
	@mkdir -p $(dir $@)
	$(TEST_CC) $(TEST_THIRD_PARTY_CFLAGS) -c $< -o $@

$(TEST_UACPI_LIB): $(TEST_UACPI_OBJS) $(TEST_TLSF_OBJ)
	@mkdir -p $(dir $@)
	rm -f $@
	$(AR) rcs $@ $(TEST_UACPI_OBJS) $(TEST_TLSF_OBJ)

$(TEST_BUILD_DIR)/test_cli: tests/test_cli.c src/common/cli.c src/common/log.c include/common/cli.h include/common/log.h tests/test_framework.h
	@mkdir -p $(dir $@)
	$(TEST_CC) $(TEST_CFLAGS) tests/test_cli.c src/common/cli.c src/common/log.c -o $@

$(TEST_BUILD_DIR)/test_aml: tests/test_aml.c src/acpi/aml.c src/acpi/ssdt_builder.c include/acpi/aml.h include/acpi/ssdt_builder.h tests/test_framework.h
	@mkdir -p $(dir $@)
	$(TEST_CC) $(TEST_CFLAGS) tests/test_aml.c src/acpi/aml.c src/acpi/ssdt_builder.c -o $@

$(TEST_BUILD_DIR)/test_smbios: tests/test_smbios.c src/uefi/smbios.c src/common/log.c $(TEST_MOCK_OBJ) include/uefi/uefi_helpers.h tests/test_framework.h
	@mkdir -p $(dir $@)
	$(TEST_CC) $(TEST_CFLAGS) tests/test_smbios.c src/uefi/smbios.c src/common/log.c $(TEST_MOCK_OBJ) -o $@

$(TEST_BUILD_DIR)/test_hob: tests/test_hob.c src/uefi/hob.c src/common/log.c $(TEST_MOCK_OBJ) include/uefi/uefi_helpers.h include/hi1620/hob_ddrc.h tests/test_framework.h
	@mkdir -p $(dir $@)
	$(TEST_CC) $(TEST_CFLAGS) tests/test_hob.c src/uefi/hob.c src/common/log.c $(TEST_MOCK_OBJ) -o $@

$(TEST_BUILD_DIR)/test_pipeline: tests/test_pipeline.c src/core/context.c src/core/pipeline.c src/core/chainload.c src/common/cli.c src/common/log.c src/uefi/hob.c src/uefi/smbios.c src/acpi/aml.c src/acpi/ssdt_builder.c $(TEST_MOCK_OBJ) tests/test_framework.h
	@mkdir -p $(dir $@)
	$(TEST_CC) $(TEST_CFLAGS) tests/test_pipeline.c src/core/context.c src/core/pipeline.c src/core/chainload.c src/common/cli.c src/common/log.c src/uefi/hob.c src/uefi/smbios.c src/acpi/aml.c src/acpi/ssdt_builder.c $(TEST_MOCK_OBJ) -o $@

$(TEST_BUILD_DIR)/test_memmap: tests/test_memmap.c src/fixes/fix_memmap.c src/uefi/memmap.c src/uefi/hob.c src/common/log.c $(TEST_MOCK_OBJ) tests/test_framework.h
	@mkdir -p $(dir $@)
	$(TEST_CC) $(TEST_CFLAGS) tests/test_memmap.c src/fixes/fix_memmap.c src/uefi/memmap.c src/uefi/hob.c src/common/log.c $(TEST_MOCK_OBJ) -o $@

$(TEST_BUILD_DIR)/test_acpi_fixes: tests/test_acpi_fixes.c src/fixes/fix_gop.c src/fixes/fix_hi1620_pcct.c src/hi1620/pcct_fix.c src/fixes/fix_hi1620_serial.c src/acpi/uacpi_kernel.c src/acpi/aml.c src/acpi/ssdt_builder.c src/uefi/acpi.c src/uefi/memmap.c src/common/log.c $(TEST_MOCK_OBJ) $(TEST_UACPI_LIB) tests/test_framework.h
	@mkdir -p $(dir $@)
	$(TEST_CC) $(TEST_CFLAGS) tests/test_acpi_fixes.c src/fixes/fix_gop.c src/fixes/fix_hi1620_pcct.c src/hi1620/pcct_fix.c src/fixes/fix_hi1620_serial.c src/acpi/uacpi_kernel.c src/acpi/aml.c src/acpi/ssdt_builder.c src/uefi/acpi.c src/uefi/memmap.c src/common/log.c $(TEST_MOCK_OBJ) $(TEST_UACPI_LIB) -o $@

$(TEST_BUILD_DIR)/test_hi1620_pcct: tests/test_hi1620_pcct.c src/hi1620/pcct_fix.c src/fixes/fix_hi1620_pcct.c src/acpi/uacpi_kernel.c src/acpi/aml.c src/acpi/ssdt_builder.c src/uefi/acpi.c src/uefi/memmap.c src/common/log.c $(TEST_MOCK_OBJ) $(TEST_UACPI_LIB) include/hi1620/pcct_fix.h tests/test_framework.h
	@mkdir -p $(dir $@)
	$(TEST_CC) $(TEST_CFLAGS) tests/test_hi1620_pcct.c src/hi1620/pcct_fix.c src/fixes/fix_hi1620_pcct.c src/acpi/uacpi_kernel.c src/acpi/aml.c src/acpi/ssdt_builder.c src/uefi/acpi.c src/uefi/memmap.c src/common/log.c $(TEST_MOCK_OBJ) $(TEST_UACPI_LIB) -o $@

$(TEST_BUILD_DIR)/test_d3000_fixes: tests/test_d3000_fixes.c src/fixes/fix_d3000_pcct.c src/fixes/fix_d3000_dbg2.c src/fixes/fix_d3000_tzcrt.c src/uefi/acpi.c src/common/log.c $(TEST_MOCK_OBJ) tests/test_framework.h
	@mkdir -p $(dir $@)
	$(TEST_CC) $(TEST_CFLAGS) tests/test_d3000_fixes.c src/fixes/fix_d3000_pcct.c src/fixes/fix_d3000_dbg2.c src/fixes/fix_d3000_tzcrt.c src/uefi/acpi.c src/common/log.c $(TEST_MOCK_OBJ) -o $@

$(TEST_BUILD_DIR)/test_dsdt_ssdt: tests/test_dsdt_ssdt.c src/fixes/fix_dsdt_missing_hid.c src/fixes/fix_hi1620_ddrc.c src/fixes/fix_hi1620_nic_subctrl.c src/fixes/fix_hi1620_pcct.c src/hi1620/pcct_fix.c src/fixes/fix_ssdt_commit.c src/acpi/uacpi_kernel.c src/acpi/aml.c src/acpi/ssdt_builder.c src/uefi/acpi.c src/uefi/memmap.c src/uefi/hob.c src/common/log.c $(TEST_MOCK_OBJ) $(TEST_UACPI_LIB) tests/test_framework.h
	@mkdir -p $(dir $@)
	$(TEST_CC) $(TEST_CFLAGS) tests/test_dsdt_ssdt.c src/fixes/fix_dsdt_missing_hid.c src/fixes/fix_hi1620_ddrc.c src/fixes/fix_hi1620_nic_subctrl.c src/fixes/fix_hi1620_pcct.c src/hi1620/pcct_fix.c src/fixes/fix_ssdt_commit.c src/acpi/uacpi_kernel.c src/acpi/aml.c src/acpi/ssdt_builder.c src/uefi/acpi.c src/uefi/memmap.c src/uefi/hob.c src/common/log.c $(TEST_MOCK_OBJ) $(TEST_UACPI_LIB) -o $@

$(TEST_BUILD_DIR)/test_patch_bl: tests/test_patch_bl.c tools/hi1620/patch_bl.c src/common/log.c include/hi1620/patch_el3.h tests/test_framework.h
	@mkdir -p $(dir $@)
	$(TEST_CC) $(TEST_CFLAGS) -DPATCH_BL_LIB tests/test_patch_bl.c tools/hi1620/patch_bl.c src/common/log.c -o $@

$(TEST_BUILD_DIR)/test_patch_ncl: tests/test_patch_ncl.c tools/hi1620/patch_ncl.c src/common/log.c include/hi1620/patch_ncl.h tests/test_framework.h
	@mkdir -p $(dir $@)
	$(TEST_CC) $(TEST_CFLAGS) -DPATCH_NCL_LIB tests/test_patch_ncl.c tools/hi1620/patch_ncl.c src/common/log.c -o $@

$(TEST_BUILD_DIR)/test_hisispi: tests/test_hisispi.c tools/hi1620/hisispi.c tools/hi1620/patch_bl.c tools/hi1620/patch_ncl.c src/common/cli.c src/common/log.c $(TEST_MOCK_OBJ) include/hi1620/patch_el3.h include/hi1620/patch_ncl.h include/uefi/uefi_hisi_spi.h tests/test_framework.h
	@mkdir -p $(dir $@)
	$(TEST_CC) $(TEST_CFLAGS) -DPATCH_BL_LIB -DPATCH_NCL_LIB tests/test_hisispi.c tools/hi1620/hisispi.c tools/hi1620/patch_bl.c tools/hi1620/patch_ncl.c src/common/cli.c src/common/log.c $(TEST_MOCK_OBJ) -o $@

test: $(TEST_BINS)
	@set -e; \
	for t in $(TEST_BINS); do \
		$(QEMU_AA64) "$$t"; \
	done

clean:
	rm -rf $(BUILD_DIR) *.o *.efi *.pdb patch_bl patch_ncl licenses.c
