/* SPDX-License-Identifier: GPL-3.0-only */

#include "layout.h"

ENTRY(run_native_payload)
SECTIONS {
    . = NATIVE_HELPER_BASE;
    image_start = .;
    .text : { *(.text.entry) *(.text*) *(.rodata*) }
    .data : { *(.data*) }
    .bss (NOLOAD) : { *(.bss*) *(COMMON) }

    ASSERT(SIZEOF(.bss) == 0, "Native helper requires initialized data")
    ASSERT(. <= NATIVE_HELPER_END, "Native helper overlaps state")

    image_limit = NATIVE_HELPER_END;
    .reprise.native 0 : { *(.reprise.native) }

    /DISCARD/ : { *(.comment) *(.ARM.attributes) *(.ARM.exidx*) *(.ARM.extab*) }
}
