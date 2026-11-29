/* SPDX-License-Identifier: GPL-3.0-only */

/*
 * Now Playing artwork drawn in the right mode.
 *
 * BitmapView's paint (0x0810012c) picks colour or mask drawing from the format
 * of its embedded static bitmap (view+0xb8), even when the view shows a
 * dynamic image ('Draw' property 0x7f05: the current track's artwork, held in
 * the view's context at view+0x15c). When that embedded bitmap is a tintable
 * mask (formats 2, 4, 8: the music-note placeholder in themes), the RGB565
 * cover is drawn in mask mode 0x21, which leaves the screen unchanged, so the
 * note stays. Read the format from the bitmap actually being drawn instead.
 *
 * Found and fixed the same way by iOpenPod (GPL-3.0):
 * docs/research/classic-now-playing-render-mode-2026-11-18.md.
 */

.syntax unified
.cpu arm926ej-s
.arm
.text
.balign 4

/* Replaces `ldrh r0, [r4, #0xb8]` at 0x081001f0; r4 = BitmapView. Only r0
 * changes; the native `cmp` that follows sets the flags. */
.global cfw_np_art_format
.type cfw_np_art_format,%function
cfw_np_art_format:
    push {r1, lr}
    ldr r0, [r4, #0x40]
    ldr r1, =0x44726177          /* 'Draw' */
    cmp r0, r1
    bne 1f
    ldr r0, [r4, #0x44]
    ldr r1, =0x7f05
    cmp r0, r1
    bne 1f
    ldr r0, [r4, #0x15c]         /* context */
    cmp r0, #0
    beq 1f
    ldr r0, [r0, #0x1c]          /* bitmap */
    cmp r0, #0
    beq 1f
    ldrh r0, [r0, #0x14]         /* its format */
    pop {r1, pc}
1:
    ldrh r0, [r4, #0xb8]
    pop {r1, pc}
.size cfw_np_art_format, .-cfw_np_art_format
.ltorg
