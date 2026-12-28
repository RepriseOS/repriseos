/* SPDX-License-Identifier: GPL-3.0-only */

#include "layout.h"

ENTRY(run_payload)
SECTIONS {
    . = HANDOFF_BASE;
    image_start = .;
    .text : { *(.text.entry) *(.text*) *(.rodata*) }
    ASSERT(execution_gate == EXECUTION_GATE, "Bds BLX target moved")
    ASSERT(bds_execution_patch == APPLE_BDS_BASE + APPLE_BDS_CPU_MODE_CALL, "Bds BLX source moved")
    .data : { *(.data*) }
    .bss (NOLOAD) : { *(.bss*) *(COMMON) }
    ASSERT(SIZEOF(.bss) == 0, "Extension requires initialized data")
    ASSERT(. <= APPLE_BDS_BASE, "Extension overlaps Bds")

    . = APPLE_BDS_BASE;
    .bdsimage : { *(.bdsimage) }
    ASSERT(SIZEOF(.bdsimage) == APPLE_BDS_BYTES, "Bds length changed")

    . = APPLE_VERSION_BASE;
    .versioncheck : { *(.versioncheck) }
    ASSERT(SIZEOF(.versioncheck) == 0x44, "Version predicate changed")

    . = STAGED_SYSINFO;
    .sysinfo : { *(.sysinfo) }
    ASSERT(SIZEOF(.sysinfo) == SYSINFO_BYTES, "SysInfo length changed")

    . = STAGED_HEADER;
    .ososheader : { *(.ososheader) }
    ASSERT(SIZEOF(.ososheader) == OSOS_HEADER_BYTES, "OSOS header length changed")

    image_limit = NATIVE_HELPER_BASE;
    .reprise.native 0 : { *(.reprise.native) }

    /DISCARD/ : { *(.comment) *(.ARM.attributes) *(.ARM.exidx*) *(.ARM.extab*) }
}
