# Boot sequence

Buttons held at startup select the system:

| Controls | System |
| --- | --- |
| No buttons | RepriseOS |
| Menu or Hold switch | Original Apple OS |
| Play/Pause | Rockbox |
| Previous | RepriseOS in Safe Mode |

The patched Rockbox bootloader reads the first three; RepriseOS reads Previous
once it has started.

While RepriseOS starts, a progress bar fills under the Apple logo. It moves as
extensions load, as the library loads and as the menus are prepared. The library's
share grows with the size of the library. A step that reports no progress moves
the bar by the time it should take, whenever it reads the disk. The bar stands
still while such a step only computes. It is full a few seconds before the menu
appears. The bar uses the artwork of Apple's Disk Mode screen from the iPod's own
firmware. `core/runtime/ui/boot_progress.c` draws it.

## Safe Mode

Hold Previous while RepriseOS starts to use it without extensions. No extension
loads for that start. "Safe Mode" appears under the progress bar once the button
is registered. A label at the bottom of the screen shows it until the next
restart. The memory rules and the disk wake apply in Safe Mode too.
`core/runtime/ui/safe_mode.c` draws both.

## After a crash

RepriseOS shows "We ran into an error" and the path of a crash report. Press
Center to restart. The report is saved to `/Reprise/Crashes/<report-id>.txt` at
the next start. It holds the saved registers and a short piece of the stack. It
lists likely return addresses found on the stack and the free and total heap.
After an uncaught C++ exception it also holds the exception's kind. Attach the
report when you open an issue. Holding Menu and Center, or a flat battery before
the next start, loses the report. A crash early in startup shows the register
screen and saves no report. Center restarts there too.

A crash inside an extension names it on the screen and in the report, with the
extension's repository as the place to open an issue. A crash in RepriseOS
itself points to the RepriseOS issues. The extension is skipped at every start
until its `.rvx` file changes: replace it with another build, or delete it,
start once and copy it back. [Safe Mode](#safe-mode) starts without any extension.

## Interfaces on trial

An interface replaces the menus. A new one that hangs or shows nothing would
leave the iPod without a menu.

RepriseOS starts a new interface on trial. If nobody used it before the iPod
started again, Apple's menus show and RepriseOS asks whether to keep it. See
[Interfaces](../rvx-sdk/docs/interface.md#trial-start).

If an interface shows nothing you can use, restart the iPod with Menu and
Center, and hold Previous while RepriseOS starts. The start after that asks
whether to keep the interface. Previous works for every interface, also for one
that ran well before.

## RepriseOS boot

```mermaid
sequenceDiagram
    actor User
    participant RB as Rockbox bootloader (NOR)
    participant Disk as iPod disk
    participant Companion as loader.bin (RAM)
    participant Apple as Apple startup and drivers
    participant OS as OSOS + RepriseOS payload

    Note over User,RB: Power-on/reset reaches the installed bootloader
    alt Menu/Hold switch
        RB->>Apple: Enter original Apple boot path
        Note over Apple,OS: Boot original Apple OS
    else Play/Pause
        RB->>Disk: Load Rockbox
        Note over RB,Disk: Start Rockbox
    else No buttons
        RB->>Disk: Read /Reprise/Firmware/reprise.bin and /Reprise/Firmware/loader.bin
        Disk-->>RB: Files staged in RAM
        RB->>Companion: Copy bootstrap to internal RAM and enter it
        Companion->>Apple: Run patched PreEfi startup
        Apple->>Apple: Initialize hardware and dispatch DXE drivers
        Apple->>Companion: Intercept handoff before normal boot selection
        Companion->>Companion: Present staged OSOS as a RAM-backed file to Bds
        Companion->>Companion: Load OSOS and copy the 960 KiB payload reservation into place
        Companion->>OS: Enter OSOS with Apple's boot context
        OS->>OS: Native code calls RepriseOS through patched hooks
    end
```

The companion adapts Apple's startup and image-loading path to the decrypted
firmware. Its Apple code patches live in RAM. Compatible companion, OSOS, and
bootloader builds share the file-loading and memory interface.

## Memory layout

The payload starts at `REPRISE_PAYLOAD_BASE` (`core/apple/native/layout.h`) and takes
up to 960 KiB. The OSOS patch starts Apple's heap at the end of the linked
payload, rounded up to 4 KiB. The companion copies the appended payload into that
reservation.

Native driver initialization matters: Rockbox disk reads do not establish
that Apple's ATA and OSOS state are initialized. The companion resumes DXE
dispatch, then intercepts the transition to Bds selection. Apple's side is
described in the reversing repository: [NOR loader](https://github.com/RepriseOS/reversing/blob/main/docs/2.0.5/nor.md)
and [OSOS startup](https://github.com/RepriseOS/reversing/blob/main/docs/2.0.5/startup.md).
