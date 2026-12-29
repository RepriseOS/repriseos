/* SPDX-License-Identifier: GPL-3.0-only */

/* The log functions for extensions (rv_log_write, rv_log_start,
 * rv_log_flush). The log itself is the core library log (libraries/log): it
 * loads when the Logging switch of an extension is on, or when a package fails
 * to start. With every switch off these functions return at once. */

#include <stdarg.h>
#include "runtime/ui/screen.h"
#include "rv_api.h"

#define PKG ((Pkg *)self)

uint32_t rv_log_write(rv_extension_handle self, uint32_t level, const char *format, ...)
{
    Pkg *p = PKG;
    const struct rvx_log_calls *log = p && p->logging == 2 && format ? rvx_log_library(0) : NULL;
    if (!log)
        return 0;
    va_list args;
    va_start(args, format);
    u32 used = log->write(p, level, format, args);
    va_end(args);
    return used;
}

void rv_log_start(rv_extension_handle self)
{
    Pkg *p = PKG;
    const struct rvx_log_calls *log = p && p->logging == 2 ? rvx_log_library(0) : NULL;
    if (log)
        log->start(p);
}

int rv_log_flush(rv_extension_handle self)
{
    return PKG ? rvx_log_drain(PKG) : NOT_FOUND;
}

void rvx_log_refused(Pkg *p, u32 index, int at_start)
{
    if (!p->refused)
        return;
    const char *reason = p->refused;
    p->refused = NULL;
    /* The switch is not read yet while the package starts. */
    uint8_t was = p->logging;
    if (at_start && rvx_log_library(1))
        p->logging = 2;
    if (p->refused_at)
        rv_log_error((rv_extension_handle)p, "module %u did not load: %s %u",
                     (unsigned)index, reason, p->refused_at - 1u);
    else
        rv_log_error((rv_extension_handle)p, "module %u did not load: %s", (unsigned)index,
                     reason);
    if (at_start)
        rvx_log_drain(p);
    p->logging = was;
}

int rvx_log_drain(Pkg *p)
{
    const struct rvx_log_calls *log = rvx_log_library(0);
    /* No switch is on while the library is unloaded. */
    return log ? log->drain(p) : NOT_FOUND;
}

/* A switch that is on loads the library. The UI task reads the disk for it,
 * at boot or when the switch turns on. A library that fails to load leaves
 * the switch as off here. */
void rvx_log_refresh(Pkg *p)
{
    uint8_t was = p->logging;
    const struct rvx_log_calls *log = NULL;
    if (!rvx_declaration(p, RV_SETTING_KEY_LOGGING))
        p->logging = 0;
    else if (rvx_get_int(p, RV_SETTING_KEY_LOGGING) && (log = rvx_log_library(1)))
        p->logging = 2;
    else
        p->logging = 1;
    if (log && was != 2)
        log->resume(p);
}
