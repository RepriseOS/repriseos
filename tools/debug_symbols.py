# SPDX-License-Identifier: GPL-3.0-only
"""Export debugger symbols from the generated firmware header."""

import argparse
import re
from pathlib import Path

NAMES = {
    "ADDR_Kernel_tasks": "ADDR_KERNEL_TASKS",
    "ADDR_Kernel_current_task": "ADDR_KERNEL_CURRENT_TASK",
    "ADDR_Kernel_task_count": "ADDR_KERNEL_TASK_COUNT",
    "ADDR_Kernel_resources": "ADDR_KERNEL_RESOURCES",
    "ADDR_Fat_lock_resource": "ADDR_FAT_LOCK_RESOURCE",
    "ADDR_Audio_DecodeLock": "ADDR_AUDIO_DECODE_LOCK",
    "ADDR_Audio_DecodePendingLock": "ADDR_AUDIO_DECODE_PENDING_LOCK",
    "ADDR_AudioOutputQueue": "ADDR_AUDIO_OUTPUT_QUEUE",
    "AudioOutputQueue_underruns": "AUDIO_OUTPUT_QUEUE_UNDERRUNS",
    "KernelTask_stack": "KERNEL_TASK_STACK",
    "KernelTask_stack_bytes": "KERNEL_TASK_STACK_BYTES",
    "KernelTask_context": "KERNEL_TASK_CONTEXT",
    "KernelTask_status": "KERNEL_TASK_STATUS",
    "KernelTask_priority": "KERNEL_TASK_PRIORITY",
    "KernelTask_thread": "KERNEL_TASK_THREAD",
    "KernelTask_bytes": "KERNEL_TASK_BYTES",
    "KernelTaskStatus_Inactive": "KERNEL_TASK_STATUS_INACTIVE",
    "KernelTaskStatus_Suspended": "KERNEL_TASK_STATUS_SUSPENDED",
    "KernelTaskStatus_Delayed": "KERNEL_TASK_STATUS_DELAYED",
    "KernelTaskStatus_Blocked": "KERNEL_TASK_STATUS_BLOCKED",
    "KernelTaskStatus_WaitMessage": "KERNEL_TASK_STATUS_WAIT_MESSAGE",
    "KernelTaskStatus_WaitResource": "KERNEL_TASK_STATUS_WAIT_RESOURCE",
    "KernelTaskStatus_WaitQueue": "KERNEL_TASK_STATUS_WAIT_QUEUE",
    "KernelTaskStatus_WaitSemaphore": "KERNEL_TASK_STATUS_WAIT_SEMAPHORE",
    "ThreadRecord_name": "THREAD_RECORD_NAME",
    "ThreadRecord_stack_base": "THREAD_RECORD_STACK_BASE",
    "KernelResource_owner": "KERNEL_RESOURCE_OWNER",
    "KernelResource_waiters": "KERNEL_RESOURCE_WAITERS",
    "KernelResource_conflicts": "KERNEL_RESOURCE_CONFLICTS",
    "KernelResource_locks": "KERNEL_RESOURCE_LOCKS",
    "KernelResource_bytes": "KERNEL_RESOURCE_BYTES",
    "KernelResource_CpuSpeed": "KERNEL_RESOURCE_CPU_SPEED",
    "KernelResource_PMU": "KERNEL_RESOURCE_PMU",
    "KernelResource_I2C0": "KERNEL_RESOURCE_I2C0",
    "ADDR_WheelState": "ADDR_WHEEL_STATE",
    "WheelState_notify_pending": "WHEEL_STATE_NOTIFY_PENDING",
    "WheelState_position": "WHEEL_STATE_POSITION",
    "WheelState_reported_position": "WHEEL_STATE_REPORTED_POSITION",
    "DisplayPipe_control": "CONTROL",
    "DisplayPipe_order": "ORDER",
    "DisplayPipe_slot0": "SLOT0",
    "DisplayPipe_slot_step": "SLOT_STEP",
    "DisplaySlot_stride": "SLOT_STRIDE",
    "DisplaySlot_format": "SLOT_FORMAT",
    "DisplaySlot_source": "SLOT_SOURCE",
    "DisplaySlot_size": "SLOT_SIZE",
    "DisplaySlot_position": "SLOT_POSITION",
    "DisplayVideoMode_YUV420": "VIDEO_MODE_YUV420",
    "DisplayLayerEnable_Layer0": "LAYER0_ENABLE",
    "DisplayLayerEnable_Video": "VIDEO_ENABLE",
    "DisplayPipe_video_mode": "VIDEO_MODE",
    "DisplayPipe_video_strides": "VIDEO_STRIDES",
    "DisplayPipe_video_source_start": "VIDEO_SOURCE_START",
    "DisplayPipe_video_source_end": "VIDEO_SOURCE_END",
    "DisplayPipe_video_plane0": "VIDEO_PLANE0",
    "DisplayPipe_video_plane1": "VIDEO_PLANE1",
    "DisplayPipe_video_plane3": "VIDEO_PLANE3",
    "DisplayPipe_video_scale": "VIDEO_SCALE",
    "DisplayPipe_video_position": "VIDEO_POSITION",
    "DisplayPipe_video_size": "VIDEO_SIZE",
    "ADDR_SelectedRowTextView_vtable": "ADDR_SELECTED_ROW_TEXT_VIEW_VTABLE",
}


def generate(header):
    defines = dict(re.findall(r"^#define (\w+) (0x[0-9a-fA-F]+)$", header, re.M))
    lines = [
        "// SPDX-License-Identifier: GPL-3.0-only",
        "// Generated from osos-2.0.5.h by tools/debug_symbols.py.",
        "",
    ]
    for source, name in NAMES.items():
        kind = "u32" if source.startswith("ADDR_") else "usize"
        lines.append(f"pub(super) const {name}: {kind} = {defines[source]};")
    layouts = {
        int(value, 16): name
        for name, value in defines.items()
        if name.startswith("RES_") and re.search(r"_(Screen|Layout)(_|$)", name)
    }
    lines.extend(
        ["", "#[rustfmt::skip]", "pub(super) const LAYOUTS: &[(u32, &str)] = &["]
    )
    for layout, name in sorted(layouts.items()):
        lines.append(f'    (0x{layout:08x}, "{name}"),')
    lines.append("];")
    return "\n".join(lines) + "\n"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("header", type=Path)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    output = (
        Path(__file__).resolve().parents[1]
        / "host/crates/reprise-device/src/debug/symbols.rs"
    )
    generated = generate(args.header.read_text())
    if args.check:
        if output.read_text() != generated:
            raise SystemExit("Debugger symbols differ from the firmware header")
    else:
        output.write_text(generated)
