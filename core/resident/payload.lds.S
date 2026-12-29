/* SPDX-License-Identifier: GPL-3.0-only */

#include "native/layout.h"
#include "osos-2.0.5.h"

ENTRY(__payload_start)
SECTIONS {
    . = REPRISE_PAYLOAD_BASE;
    __payload_start = .;
    __payload_capacity = REPRISE_PAYLOAD_BYTES;
    __payload_file_offset = REPRISE_PAYLOAD_FILE_OFFSET;
    __osos_load_offset = OSOS_RUNTIME_FILE_OFFSET;
    .text : { *(.text.entry) *(.text*) *(.rodata*) }
    .reprise.reserved : {
        __rvx_reserved_start = .;
        *(.reprise.reserved)
        __rvx_reserved_end = .;
    }
    .data : { *(.data*) }
    . = ALIGN(4);
    .bss (NOLOAD) : {
        __bss_start = .;
        *(.bss*) *(COMMON)
        . = ALIGN(4);
        __bss_end = .;
    }
    __payload_end = .;
    __payload_limit = ALIGN(0x1000);
    ASSERT(__payload_limit <= REPRISE_PAYLOAD_BASE + REPRISE_PAYLOAD_BYTES,
           "RepriseOS payload exceeds reserved memory")
    .reprise.patch 0 (INFO) : { *(.reprise.patch) }
    /DISCARD/ : { *(.comment) *(.ARM.attributes) *(.ARM.exidx*) *(.ARM.extab*) }
}
