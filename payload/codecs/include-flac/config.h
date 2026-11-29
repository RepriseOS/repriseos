/* SPDX-License-Identifier: GPL-3.0-only */
/* Stand-in for Rockbox's config.h, included by libffmpegFLAC's arm.S. */
#ifdef __ASSEMBLER__
.syntax unified
.macro ldmpc cond="", order="ia", regs
    ldm\order\cond sp!, { \regs, pc }
.endm
.macro ldrpc cond=""
    ldr\cond pc, [sp], #4
.endm
#endif
