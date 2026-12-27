/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/loader/package.h"
#include "runtime/services/text.h"
#include "resident/settings/store.h"
#include "reprise.h"

/* Installed packages, including idle libraries, then rejected files. */
Pkg *rvx_extension_at(u32 index)
{
    for (Pkg *p = rvx_packages; p; p = p->next)
        if (!index--)
            return p;
    for (Pkg *p = rvx_rejected; p; p = p->next)
        if (!index--)
            return p;
    return NULL;
}

uint32_t reprise_extension_count(void)
{
    u32 count = 0;
    while (rvx_extension_at(count))
        count++;
    return count;
}

/* Manifest text `field`; "" when the manifest has none. The name (1) and the
 * description (2) come from the pool in the iPod's language. */
static const char *manifest_text(const Pkg *p, unsigned field)
{
    if (p->pool && (field == 1 || field == 2))
        return rvx_text(p, (uint16_t)field);
    u32 offset = p->manifest ? p->manifest->text[field] : 0;
    return p->manifest && offset < p->manifest->strings ? p->strings + offset : "";
}

/* The manifest's library at `index`, NULL past the last. */
static const char *library_id(const Pkg *p, u32 index, int *is_optional)
{
    if (!p || !p->manifest || index >= p->manifest->library_count)
        return NULL;
    const char *s = p->strings + p->manifest->libraries;
    for (u32 i = 0; i < index; i++)
        while (*s++) {
        }
    if (is_optional)
        *is_optional = rvx_optional(p, index);
    return s;
}

int reprise_extension(uint32_t index, struct reprise_extension *out)
{
    Pkg *p = rvx_extension_at(index);
    if (!p || !out)
        return 0;
    int failed = p->state == 3;
    out->path = p->path;
    out->id = p->id;
    out->name = manifest_text(p, 1);
    out->description = manifest_text(p, 2);
    out->version = manifest_text(p, 3);
    out->author = manifest_text(p, 4);
    out->note = manifest_text(p, 7);
    /* A category past a byte reads as 255, one Extensions does not know. */
    u32 category =
        p->manifest && !rvx_is_library(p->manifest) ? p->manifest->category : 0;
    out->category = category > 0xff ? 0xff : (uint8_t)category;
    out->stability = p->manifest ? (uint8_t)(p->manifest->flags & 3) : 0;
    out->state = failed ? p->failure : RVX_RUNNING;
    out->kind = p->manifest && rvx_is_library(p->manifest)
                    ? REPRISE_EXTENSION_KIND_LIBRARY
                    : REPRISE_EXTENSION_KIND_EXTENSION;
    int library = failed && (p->failure == RVX_FAIL_NO_LIBRARY ||
                             p->failure == RVX_FAIL_LIBRARY_SYMBOL);
    out->library = library ? library_id(p, p->library, NULL) : NULL;
    out->holder = failed && p->failure == RVX_FAIL_CONFLICT && p->holder
                      ? manifest_text(p->holder, 1)
                      : NULL;
    out->live = p->live;
    out->peak = p->peak;
    return 1;
}

const char *reprise_extension_library(uint32_t index, uint32_t n, int *is_optional)
{
    return library_id(rvx_extension_at(index), n, is_optional);
}

int reprise_extension_loaded(uint32_t index)
{
    Pkg *p = rvx_extension_at(index);
    return p && p->state == 2;
}

uint32_t reprise_core_bytes(void)
{
    return rvx_core_bytes();
}

int reprise_extension_logging(uint32_t index)
{
    Pkg *p = rvx_extension_at(index);
    return p && p->state == 2 ? p->logging : 0;
}

int reprise_extension_logging_set(uint32_t index, int state)
{
    Pkg *p = rvx_extension_at(index);
    if (state != REPRISE_SWITCH_OFF && state != REPRISE_SWITCH_ON)
        return BAD_ARGUMENT;
    return p && p->state == 2 ? rvx_set_logging(p, state == REPRISE_SWITCH_ON)
                              : NOT_FOUND;
}

int reprise_extension_smooth_motion(uint32_t index)
{
    Pkg *p = rvx_extension_at(index);
    return p && p->state == 2 ? p->smooth_motion : REPRISE_SWITCH_NONE;
}

int reprise_extension_smooth_motion_set(uint32_t index, int state)
{
    Pkg *p = rvx_extension_at(index);
    if (state != REPRISE_SWITCH_OFF && state != REPRISE_SWITCH_ON)
        return BAD_ARGUMENT;
    return p && p->state == 2 ? rvx_set_smooth_motion(p, state == REPRISE_SWITCH_ON)
                              : NOT_FOUND;
}
