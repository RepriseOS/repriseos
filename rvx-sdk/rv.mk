# SPDX-License-Identifier: GPL-3.0-only
# Builds one extension into OUT/<id>.rvx from its manifest.toml: every module in
# the manifest's order (main first), the core and the libraries it lists, its
# assets, and the Notice and Licence pages of its credits.toml.
# A Makefile names each module's sources and includes this file:
#
#   main_SOURCES := main.c       # C and assembly sources of module `main`, as Thumb
#   main_ARM_SOURCES := dsp.c    # optional: compiled as ARM
#   EXTRA_CFLAGS := -I../shared  # optional, set before the include
#   LIBRARY_PATH := ..           # optional: where the listed libraries' directories are
#   include $(or $(SDK),$(error set SDK to an unpacked RVX SDK))/rv.mk
#   $(OUT)/main-arm/vendor/%.o: ARM_CFLAGS += -w  # optional, after the include: flags
#                                                  # for some objects (CFLAGS for Thumb)
#
# `make check` runs tests/run.py with the SDK when the extension has one.

SDK ?= $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
CROSS_COMPILE ?= arm-elf-eabi-
OUT ?= build
PYTHON ?= python3 -B
include $(SDK)/rv_firmware.mk
SDK_SOURCES := rv_libc.c rv_canvas.c rv_memory.S rv_divide.S
SDK_OBJECTS := $(addprefix $(OUT)/,$(addsuffix .o,$(basename $(SDK_SOURCES))))

# The id, modules, libraries and assets, as the manifest says; not
# read for `make clean`, which must work whatever the manifest holds.
$(OUT)/manifest.mk: manifest.toml $(wildcard credits.toml) $(SDK)/manifest.py $(SDK)/manifest_lists.py $(SDK)/credits.py | $(OUT)
	$(PYTHON) $(SDK)/manifest.py makefile $< > $@
ifneq ($(filter-out clean,$(or $(MAKECMDGOALS),all)),)
include $(OUT)/manifest.mk
endif
ID := $(MANIFEST_ID)
MODULES := $(MANIFEST_MODULES)
LIBRARY_PATH ?= ..
# A library the core answers itself is declared in the SDK as <id>.toml, its
# header beside it. Any other library is an extension directory under
# LIBRARY_PATH.
sdk_library = $(wildcard $(SDK)/$(1).toml)
library_manifest = $(or $(call sdk_library,$(1)),$(LIBRARY_PATH)/$(1)/manifest.toml)
LIBRARIES := $(foreach l,$(MANIFEST_LIBRARIES),$(if $(call sdk_library,$(l)),,$(LIBRARY_PATH)/$(l)))
ASSETS ?= $(MANIFEST_ASSETS)
# credits.toml and the files it names, packed as the entries notice and
# license (docs/credits.md); rvx-pack reports a missing one.
CREDITS_FILES := $(SDK)/credits.py $(wildcard $(MANIFEST_CREDITS))
# translations/en.toml names the texts the descriptors show (docs/translations.md);
# the other translations/<tag>.toml translate them. rv_format reads numbered
# arguments (%2$u) in an extension that has a translation.
TRANSLATIONS ?= $(wildcard translations/*.toml)
TRANSLATED := $(filter-out translations/en.toml,$(TRANSLATIONS))
# $(call remember,name,text) writes text to $(OUT)/name when it differs. A rule
# that depends on the file runs when the text changes. The package depends on
# the list of translation files, the text ids on en.toml being there, and
# optional.h on another language being there.
remember = $(shell mkdir -p $(OUT) && { printf '%s\n' '$(2)' | cmp -s - $(OUT)/$(1) || \
    printf '%s\n' '$(2)' > $(OUT)/$(1); })
$(call remember,translations.list,$(TRANSLATIONS))
$(call remember,translations.english,$(wildcard translations/en.toml))
$(call remember,translations.other,$(if $(TRANSLATED),yes))
LIBRARY_MANIFESTS := $(foreach l,$(MANIFEST_LIBRARIES),$(call library_manifest,$(l)))
OPTIONAL_MANIFESTS := $(foreach l,$(MANIFEST_OPTIONAL),$(call library_manifest,$(l)))
# The core is the library every module imports its services from.
CORE_MANIFEST ?= $(SDK)/core.toml

CC := $(CROSS_COMPILE)gcc
CFLAGS := -mcpu=arm926ej-s -mthumb -mthumb-interwork -mlong-calls -Os -std=c11 \
    -ffreestanding -fno-builtin -fno-common -fno-pic -fno-jump-tables \
    -fno-unwind-tables -fno-asynchronous-unwind-tables -Wall -Wextra -Werror \
    -Wno-missing-field-initializers \
    -I$(SDK) $(addprefix -I,$(LIBRARIES)) $(EXTRA_CFLAGS)
# Every source sees the exports a core may lack declared weak: those of the
# optional libraries and the core's newer than the manifest's api. A test
# against NULL is kept, and a bare call to one fails to compile. The header is
# replaced only when it changes, so an edit elsewhere in the manifest rebuilds
# nothing. RV_FORMAT_IMPORT makes rv_vformat call the core's formatter.
OPTIONAL_HEADER := $(OUT)/optional.h
CFLAGS += -include $(OPTIONAL_HEADER)
$(OPTIONAL_HEADER): manifest.toml $(CORE_MANIFEST) $(OPTIONAL_MANIFESTS) $(SDK)/manifest.py \
    $(OUT)/translations.other | $(OUT)
	$(PYTHON) $(SDK)/manifest.py optional $< $(CORE_MANIFEST) $(OPTIONAL_MANIFESTS) > $@.new
	$(if $(TRANSLATED),echo '#define RV_FORMAT_POSITIONAL' >> $@.new)
	grep -q 'define rv_format_args(' $@.new || echo '#define RV_FORMAT_IMPORT' >> $@.new
	cmp -s $@.new $@ && rm $@.new || mv $@.new $@
# The text ids of translations/en.toml, RV_TEXT_<key>, the same way; every
# object depends on it, so a changed key list rebuilds them. An extension
# without en.toml gets the stock ids alone.
TEXT_HEADER := $(OUT)/translations.h
CFLAGS += -include $(TEXT_HEADER)
$(TEXT_HEADER): $(wildcard translations/en.toml) $(OUT)/translations.english \
    $(SDK)/translations.py | $(OUT)
	$(PYTHON) $(SDK)/translations.py header translations/en.toml > $@.new
	cmp -s $@.new $@ && rm $@.new || mv $@.new $@
ARM_CFLAGS := $(filter-out -mthumb,$(CFLAGS)) -marm -fno-optimize-sibling-calls
# ld emits no relocation for the target in an ARM-to-Thumb veneer.
# Keep it PC-relative so the call still works after RVX moves the module.
LDFLAGS := -nostdlib -Wl,-T,$(SDK)/rvx.lds -Wl,--emit-relocs -Wl,--gc-sections \
    -Wl,--pic-veneer -Wl,--just-symbols=$(SDK)/$(RV_FIRMWARE_LD) -lgcc

# A library's own exports stay through --gc-sections; the exports of the core
# and of the listed libraries link as 0, and rvx-pack turns the words that
# name them into imports the loader fills in.
SCRIPTS := $(OUT)/exports.ld $(OUT)/imports.ld
$(OUT)/exports.ld: manifest.toml | $(OUT)
	$(PYTHON) $(SDK)/manifest.py exports $< > $@
$(OUT)/imports.ld: manifest.toml $(CORE_MANIFEST) $(LIBRARY_MANIFESTS) | $(OUT)
	$(PYTHON) $(SDK)/manifest.py imports $(CORE_MANIFEST) $(LIBRARY_MANIFESTS) > $@
comma := ,
LDFLAGS += $(addprefix -Wl$(comma)-T$(comma),$(SCRIPTS))

# One object per source, with the headers it includes as dependencies.
define module_rules
$(1)_OBJECTS := $$(patsubst %,$(OUT)/$(1)/%.o,$$($(1)_SOURCES)) \
    $$(patsubst %,$(OUT)/$(1)-arm/%.o,$$($(1)_ARM_SOURCES))
$(OUT)/$(1).elf: $$($(1)_OBJECTS) $(SDK_OBJECTS) $(SDK)/rvx.lds $(SDK)/$(RV_FIRMWARE_LD) $(SDK)/rv.mk $(SCRIPTS) | $(OUT)
	$(CC) $(CFLAGS) $$(filter %.o,$$^) $(LDFLAGS) -Wl,-Map,$$(@:.elf=.map) -o $$@
$(OUT)/$(1)/%.o: % $(OPTIONAL_HEADER) $(TEXT_HEADER)
	@mkdir -p $$(dir $$@)
	$(CC) $$(CFLAGS) -MMD -MP -c $$< -o $$@
$(OUT)/$(1)-arm/%.o: % $(OPTIONAL_HEADER) $(TEXT_HEADER)
	@mkdir -p $$(dir $$@)
	$(CC) $$(ARM_CFLAGS) -MMD -MP -c $$< -o $$@
-include $$($(1)_OBJECTS:.o=.d)
endef
$(foreach module,$(MODULES),$(eval $(call module_rules,$(module))))

# The SDK's own sources go into every module, each function and object in its
# own section, so --gc-sections keeps only those used.
define sdk_rules
$(OUT)/$(basename $(1)).o: $(SDK)/$(1) $(OPTIONAL_HEADER) $(TEXT_HEADER) | $(OUT)
	$(CC) $(CFLAGS) -ffunction-sections -fdata-sections -fno-tree-loop-distribute-patterns \
	    -MMD -MP -c $$< -o $$@
-include $(OUT)/$(basename $(1)).d
endef
$(foreach source,$(SDK_SOURCES),$(eval $(call sdk_rules,$(source))))

all: $(OUT)/$(ID).rvx

ELVES := $(addprefix $(OUT)/,$(addsuffix .elf,$(MODULES)))
$(OUT)/$(ID).rvx: manifest.toml $(SDK)/osos-2.0.5.h $(SDK)/manifest.py $(ELVES) $(ASSETS) $(CREDITS_FILES) $(TRANSLATIONS) $(OUT)/translations.list \
    $(CORE_MANIFEST) $(LIBRARY_MANIFESTS)
	$(PYTHON) $(SDK)/rvx-pack $@ $< $(ELVES) --prefix $(CROSS_COMPILE) \
	    --api $(RV_API) --firmware $(RV_FIRMWARE_ID) --cost $(OUT)/$(ID).cost.json \
	    $(addprefix --library ,$(CORE_MANIFEST) $(LIBRARY_MANIFESTS))

$(OUT):
	mkdir -p $@

clean:
	rm -rf $(OUT)

ifneq ($(wildcard tests/run.py),)
check:
	$(PYTHON) tests/run.py $(SDK)
.PHONY: check
endif

.PHONY: all clean
.DELETE_ON_ERROR:
.DEFAULT_GOAL := all
