# Logging

An extension that declares the Logging switch writes a log to `/Reprise/Logs/<id>/`. The listener turns it on or off in Settings > Extensions, on the extension's page.

```c
static const struct rv_setting settings[] = {
    RV_SETTING_LOGGING(0), /* 1: on until the listener turns it off */
};
```

| Call | |
|---|---|
| `rv_log_write(self, level, format, ...)` | adds one line, formatted as `rv_format` does, and returns the bytes waiting for the disk; 0 while logging is off. Any task |
| `rv_log_debug`, `rv_log_info`, `rv_log_warn`, `rv_log_error(self, format, ...)` | `rv_log_write` with `RV_LOG_LEVEL_DEBUG`, `RV_LOG_LEVEL_INFO`, `RV_LOG_LEVEL_WARN` or `RV_LOG_LEVEL_ERROR` |
| `rv_log_start(self)` | makes the next line open a new file. Any task |
| `rv_log_flush(self)` | writes the waiting lines to the file: `RV_OK` once they are there, `RV_NOT_FOUND` while logging is off or after a failed write, `RV_CONFLICT` while the core writes them. A task that may use the disk, such as the UI task |

## Files

- Files are numbered: `1.log`, `2.log` and on. The folder keeps the newest 5.
- `/Reprise/Logs` is the core's folder. A manifest cannot name `Logs` as `content`.
- A new file opens after `rv_log_start` and once a file reaches 1 MiB. After a restart the lines continue the newest file.
- A header line with the date, the time, the extension id and its version starts each file and each restart's lines.
- Each line starts with `D`, `I`, `W` or `E` for its level.
- A line holds at most 512 bytes. The core writes text as valid UTF-8 and turns control characters into spaces.

## A failed start

An extension can show "Could not be loaded" on its page in Settings > Extensions. The core has then written the check that failed to the extension's log. It does so with Logging off too, and for an extension without the switch:

```
E module 0 did not load: no labels in screen 2
```

- Screens and hooks count from 0, in the order of the descriptor.
- Other failures, such as too little memory or a missing library, have a text of their own on the page.
- A module that loads after the start writes the line only with Logging on.

## Buffer

- Lines wait in a 4 KiB buffer the core allocates on the first line. It counts against the extension's heap.
- A line larger than the free space in the buffer is dropped. The next write to disk adds `[N lines dropped]`.
- The core writes the buffer to disk at `rv_log_flush`, before the iPod sleeps and whenever it saves settings.
- `rv_log_flush` uses the disk. Call it outside any directory lock the extension holds.
- When a write to disk fails, logging stops until the next `rv_log_start` or until the listener turns Logging on again.

Turning Logging off discards the waiting lines. Reset All Settings sets the switch back to the declared default. `rv_setting_int_get(self, RV_SETTING_KEY_LOGGING)` reads the switch; only the core writes it.
