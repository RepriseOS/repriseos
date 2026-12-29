# System

`rv_system.h` holds small calls to Apple's firmware that many extensions need. They are inline and need no manifest entry.

| Call | |
|---|---|
| `rv_clock_us()` | microseconds, for measuring how long something takes. Any context |
| `rv_task_sleep(ms)` | waits `ms` milliseconds and lets other tasks run. `ms` is 1 or more. Background tasks |
| `rv_disk_mode_active()` | 1 while a computer has the disk or is getting it, and until the music library has loaded again. Any task. See [Disk mode](#disk-mode) |
| `rv_stock_bitmap(id)` | Apple's picture `id`, for `rv_gfx_bitmap`. NULL when there is none. UI task |

## Measuring time

```c
uint32_t started = rv_clock_us();
work();
uint32_t took = rv_clock_us() - started;
```

The count starts again from 0 after about 71 minutes. The subtraction stays right across that, for times shorter than 71 minutes. The count also starts again when the iPod wakes from a sleep.

## Waiting

`rv_task_sleep` stops the task that calls it. On the UI task the screen and the buttons stop with it. Use `rv_timer_start` there.

## Disk mode

Do not open files while `rv_disk_mode_active()` gives 1. The `run` of a [library step](media.md#work-before-the-library-loads) is the exception: files work there.

It also gives 1 during `rv_media_library_reload`. It gives 0 while the iPod starts.

## Apple's pictures

`id` is a `RES_*_Image` or `RES_*_Bitmap` of `osos-2.0.5.h`.

```c
const void *mark = rv_stock_bitmap(RES_System_ScrollbarTop_Image);
if (mark)
    rv_gfx_bitmap(x, y, mark);
```

The firmware owns the picture. Do not free or change it. A theme can replace it, so ask on every draw.
