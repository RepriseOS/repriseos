/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/ui/screen.h"
#include "resident/cfw.h"
#include "osos.h"
#include "runtime/ui/native/native_ui.h"
#include "rv_debug.h"

void rvx_cleanup(Pkg *p)
{
    rvx_stop_timers(p, NULL);
    rvx_drop_posts(p, NULL);
    while (p->files)
        rvx_file_close(p, p->files);
    p->resource_texts = NULL;
    p->log = NULL;
    rvx_free_all(p);
}

static u32 format(char *out, u32 cap, u32 n, const char *suffix)
{
    char digits[16];
    u32 i = 0, j = 0, group = 0;
    do {
        if (group == 3) {
            digits[i++] = ',';
            group = 0;
        }
        digits[i++] = '0' + n % 10;
        n /= 10;
        group++;
    } while (n);
    while (i && j + 1 < cap)
        out[j++] = digits[--i];
    while (*suffix && j + 1 < cap)
        out[j++] = *suffix++;
    if (cap)
        out[j] = 0;
    return j;
}

uint32_t rv_format_number(char *out, uint32_t cap, uint32_t n)
{
    return format(out, cap, n, "");
}

uint32_t rv_format_size(char *out, uint32_t cap, uint32_t n)
{
    u32 unit = n >= 1048576 ? 1048576 : 1024;
    u32 tenth = ((n % unit) * 10 + unit / 2) / unit;
    char suffix[] = {'.', '0' + tenth % 10, ' ', unit == 1024 ? 'K' : 'M', 'B', 0};
    return format(out, cap, n / unit + tenth / 10, suffix);
}

/* The core's exports (rvx-sdk/core.toml) that call the runtime's own
 * functions. A handle is the extension's package. */
#define PKG ((Pkg *)self)

int rv_hook_bind(rv_extension_handle self, const struct rv_hook *hook)
{
    return rvx_bind(PKG, (const struct rvx_hook *)hook);
}

int rv_hook_unbind(rv_extension_handle self, const struct rv_hook *hook)
{
    return rvx_unbind(PKG, (const struct rvx_hook *)hook);
}

int32_t rv_setting_int_get(rv_extension_handle self, uint16_t key)
{
    return rvx_shown_value(PKG, key);
}

int rv_setting_int_set(rv_extension_handle self, uint16_t key, int32_t value)
{
    return rvx_set_int(PKG, key, value);
}

uint32_t rv_setting_read(rv_extension_handle self, uint16_t key, void *out,
                         uint32_t capacity)
{
    return rvx_read_setting(PKG, key, out, capacity);
}

int rv_setting_write(rv_extension_handle self, uint16_t key, uint8_t type,
                     const void *data, uint32_t bytes)
{
    return rvx_write_setting(PKG, key, type, data, bytes);
}

int rv_sleep_timer_count(void)
{
    return rvx_sleep_timer_count();
}

int rv_sleep_timer_minutes(int choice)
{
    return rvx_sleep_timer_minutes(choice);
}

int rv_sleep_timer_get(int *choice, uint32_t *minutes_left)
{
    return rvx_sleep_timer_get(choice, minutes_left);
}

int rv_sleep_timer_set(rv_extension_handle self, int choice)
{
    (void)self;
    return rvx_sleep_timer_set(choice);
}

int rv_setting_flush(rv_extension_handle self)
{
    cfw_rvx_flush();
    return rvx_settings_dirty(PKG) ? RV_DISK_ERROR : RV_OK;
}

void *rv_alloc(rv_extension_handle self, uint32_t bytes)
{
    return rvx_alloc(PKG, bytes);
}

void rv_free(rv_extension_handle self, void *block)
{
    rvx_free(PKG, block);
}

uint32_t rv_heap_free_bytes(void)
{
    return RV_FIELD(*(void **)ADDR_MainHeap, MainHeap_free_bytes, uint32_t);
}

uint32_t rv_irq_save(void)
{
    return cfw_rvx_lock();
}

void rv_irq_restore(uint32_t state)
{
    cfw_rvx_unlock(state);
}

int rv_module_load(rv_extension_handle self, uint32_t module)
{
    return rvx_load(PKG, module);
}

void rv_module_unload(rv_extension_handle self, uint32_t module)
{
    rvx_unload(PKG, module, (u32)__builtin_return_address(0));
}

const void *rv_module_service(rv_extension_handle self, uint32_t module)
{
    return rvx_service(PKG, module);
}

const void *rv_extension_service(const char *id)
{
    return rvx_extension_service(id);
}

int rv_ui_push(rv_extension_handle self, const char *screen, void *arg)
{
    return rvx_push(PKG, screen, arg);
}

void rv_ui_pop(rv_extension_handle self)
{
    rvx_pop(PKG);
}

int rv_ui_close(rv_extension_handle self, const char *screen)
{
    return rvx_close(PKG, screen);
}

int rv_ui_screen_is_top(rv_extension_handle self, const char *screen)
{
    return rvx_is_top(PKG, screen);
}

void rv_ui_select(rv_extension_handle self, const char *screen, uint32_t row)
{
    rvx_select(PKG, screen, row);
}

int rv_ui_look_set(rv_extension_handle self, const struct rv_look *look)
{
    return rvx_look(PKG, look);
}

uint32_t rv_ui_stock_view(uint32_t view)
{
    return rvx_stock_view(view);
}

void *rv_asset_load(rv_extension_handle self, const char *name, uint32_t *bytes)
{
    return rvx_asset_load(PKG, name, bytes);
}

int rv_asset_read(rv_extension_handle self, const char *name, uint32_t offset, void *out,
                  uint32_t bytes, uint32_t *got)
{
    return rvx_asset_read(PKG, name, offset, out, bytes, got);
}

int rv_asset_open(rv_extension_handle self, const char *name, struct rv_file **file)
{
    return rvx_asset_open(PKG, name, (File **)file);
}

int rv_asset_provider_set(rv_extension_handle self,
                          const struct rv_asset_provider *provider)
{
    return rvx_provider(PKG, provider);
}

int rv_file_open(rv_extension_handle self, const char *name, enum rv_file_mode mode,
                 struct rv_file **file)
{
    return rvx_file_open(PKG, name, mode, (File **)file);
}

int rv_file_read(rv_extension_handle self, struct rv_file *file, void *out,
                 uint32_t bytes, uint32_t *got)
{
    return rvx_file_read(PKG, (File *)file, out, bytes, got);
}

int rv_file_read_async(rv_extension_handle self, struct rv_file *file, void *out,
                       uint32_t bytes, void (*done)(void *arg, int result, uint32_t got),
                       void *arg)
{
    return rvx_file_read_async(PKG, (File *)file, out, bytes, done, arg);
}

int rv_file_write(rv_extension_handle self, struct rv_file *file, const void *data,
                  uint32_t bytes)
{
    return rvx_file_write(PKG, (File *)file, data, bytes);
}

int rv_file_seek(rv_extension_handle self, struct rv_file *file, uint32_t offset)
{
    return rvx_file_seek(PKG, (File *)file, offset);
}

void rv_file_close(rv_extension_handle self, struct rv_file *file)
{
    rvx_file_close(PKG, (File *)file);
}

int rv_file_delete(rv_extension_handle self, const char *name)
{
    return rvx_file_delete(PKG, name);
}

int rv_folder_list(rv_extension_handle self, const char *name,
                   void (*each)(const char *entry, int is_folder, void *arg), void *arg)
{
    return rvx_folder_list(PKG, name, each, arg);
}

int rv_content_open(rv_extension_handle self, const char *name, struct rv_file **file)
{
    return rvx_content_open(PKG, name, (File **)file);
}

int rv_content_list(rv_extension_handle self, const char *name,
                    void (*each)(const char *entry, int is_folder, void *arg), void *arg)
{
    return rvx_content_list(PKG, name, each, arg);
}

int rv_firmware_open(rv_extension_handle self, struct rv_file **file)
{
    return rvx_firmware_open(PKG, (File **)file);
}

int rv_file_open_path(rv_extension_handle self, const char *path, struct rv_file **file)
{
    return rvx_volume_open(PKG, path, (File **)file);
}

int rv_file_size(rv_extension_handle self, struct rv_file *file, uint32_t *bytes)
{
    return rvx_file_size(PKG, (File *)file, bytes);
}

const char *rv_text(rv_extension_handle self, rv_text_id id)
{
    return rvx_text(PKG, id);
}

const char *rv_text_locale(void)
{
    return rvx_text_locale();
}

int rv_language_set(rv_extension_handle self, const char *tag)
{
    return rvx_text_language(PKG, tag);
}

int rv_media_library_reload(rv_extension_handle self)
{
    return rvx_library_reload(PKG);
}

int rv_media_library_reload_offer(rv_extension_handle self, const char *title,
                                  const char *detail, void (*later)(void *arg), void *arg)
{
    return rvx_library_reload_offer(PKG, title, detail, later, arg);
}

int rv_media_library_step_set(rv_extension_handle self,
                              const struct rv_library_step *step)
{
    return rvx_library_step(PKG, step);
}

int rv_media_library_step_stop(void)
{
    return rvx_library_step_stop();
}

/* The record's `file` is the package id, which a package's file name
 * matches for every first-party extension. Rejected packages are on their
 * own list and absent here. */
static struct rv_debug_info debug = {
    CFW_BUILD_ID,
    &rvx_packages,
    offsetof(struct rvx_package, next),
    offsetof(struct rvx_package, owner),
    offsetof(struct rvx_package, id),
    offsetof(struct rvx_package, live),
    offsetof(struct rvx_package, peak),
    offsetof(struct rvx_package, failure),
    0,
};

/* MainHeap is set while Apple boots, after this record is linked. */
const struct rv_debug_info *rv_debug_info(void)
{
    debug.heap = *(void **)ADDR_MainHeap;
    return &debug;
}

int rv_debug_site_argc(uint32_t site)
{
    return rvx_site_argc(site);
}

void (*volatile rvx_trace_probe)(u32 kind, u32 argument);

rv_trace_probe volatile *rv_debug_trace_slot(void)
{
    return &rvx_trace_probe;
}
