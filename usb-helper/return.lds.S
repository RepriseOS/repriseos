#include "memory.h"

ENTRY(return_start)
SECTIONS {
 . = RETURN_ADDR; .text : { *(.start) *(.text*) *(.rodata*) }
 .data : { *(.data*) } .bss : { *(.bss*) *(COMMON) }
 ASSERT(SIZEOF(.bss) == 0, "return BSS")
 ASSERT(. < RETURN_LIMIT, "return size")
}
