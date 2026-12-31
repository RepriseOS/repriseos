# USB connections

`rv_usb.h` (API 2.37) decides what a computer gets when it is plugged in: the disk, a charge only, or a USB function an extension hosts, such as an audio output, media keys or MIDI. Apple's disk mode stays the default while no extension watches.

## Picking a connection

| Call | Does | Task |
|---|---|---|
| `rv_usb_watch` | Registers the picker's event callback and its `arg` (API 2.38), or ends the watch with NULL | UI |
| `rv_usb_select` | Answers `RV_USB_COMPUTER` for the current cable | UI |
| `rv_usb_capabilities` | The `RV_USB_HAS_*` bits of this core | any |

A computer that asks for the disk raises `RV_USB_COMPUTER`. The core holds Apple's disk mode request until the picker selects a mode, and the computer waits for the disk meanwhile. Chargers and cars on Apple's accessory configuration ask for no disk, so they raise no event.

| Mode | Result |
|---|---|
| `RV_USB_DISK` | Apple's disk mode, as without the picker |
| `RV_USB_CHARGE` | The iPod keeps the disk and charges until `RV_USB_DISCONNECTED` |
| `RV_USB_FUNCTION` | The iPod reconnects as the open function; `RV_NOT_FOUND` while none is open, `RV_CONFLICT` when the reconnect is refused |

After an error `rv_usb_select` leaves the question open and the computer keeps waiting. Select another mode then.

`RV_USB_DISCONNECTED` follows when the cable comes out. It also follows when a connected function loses the computer or when the computer does not answer for 30 seconds. A car that asks for the disk and then selects the accessory configuration also raises it. With the cable in, a function reconnects as Apple's, and the computer can raise `RV_USB_COMPUTER` again.

One extension picks at a time. `rv_usb_watch` returns `RV_ALREADY_BOUND` while another extension watches and `RV_CONFLICT` while this one does. The core ends the watch when the module that holds the callback or `arg` unloads. A computer waiting for the choice then gets the disk, unless a holder keeps it. A function connection reconnects as Apple's.

The callback may select at once, for a fixed preference, or open a dialog and select from its button. Only one extension watches, so only one extension offers modes to the computer.

## Keeping the disk

`rv_usb_hold_disk(self, 1)` keeps the disk on the iPod for every computer. Developer Tools uses it for its Disk Mode switch. Apple posts no disk request while a holder keeps the disk, so a picker gets no `RV_USB_COMPUTER`. A hold that starts during a question makes `rv_usb_select` return `RV_CONFLICT` for `RV_USB_DISK` and `RV_USB_FUNCTION`. `rv_usb_hold_disk` returns `RV_ALREADY_BOUND` while another extension holds the disk. While a computer has the disk, `rv_usb_watch` and `rv_usb_hold_disk(self, 1)` return `RV_CONFLICT`.

## Seeing disk commands

A filter on `RV_SITE_USBMSC_ProcessCommandBlockWrapper_call` gets every disk command of a computer before it runs. `rv_usb_disk_command` tells writes from reads and names the blocks of a write.

```c
static uint32_t on_command(void *msc, const uint8_t *cbw, const void *next)
{
    uint32_t first, count;
    if (rv_usb_disk_command(cbw, &first, &count) != RV_USB_DISK_READS)
        changed = 1;
    return rv_hook_next(next, (uint32_t)msc, (uint32_t)cbw, 0, 0, 0, 0);
}

static const struct rv_hook hooks[] = {
    RV_HOOK_FILTER(RV_SITE_USBMSC_ProcessCommandBlockWrapper_call, on_command),
};
```

The computer waits for the handler. Do not use files in it: the computer has the disk.

## Hosting a function

| Call | Does | Task |
|---|---|---|
| `rv_usb_open` | Checks and keeps the function's descriptors and callbacks | UI |
| `rv_usb_close` | Ends the function; a connected one reconnects as Apple's | UI |
| `rv_usb_submit` | Queues a bulk or interrupt transfer | any |

One function is open at a time. Open it when the picker connects it and close it when the cable comes out, so other extensions can open theirs on the next connection.

A function is the extension's interfaces on Apple's controller. The extension writes its interface, class and endpoint descriptors at high speed, without the configuration descriptor. The core adds the configuration descriptor and the full-speed set, and serves the device descriptor with Apple's vendor and product ids. `serial_suffix` adds a letter to Apple's serial number, so the computer keeps the function's drivers apart from the disk's. `product` names the device in the computer's settings.

Apple's controller has fixed endpoint addresses:

| Endpoint | Types |
|---|---|
| `RV_USB_EP_02` | bulk, interrupt or isochronous OUT |
| `RV_USB_EP_83` | bulk or interrupt IN |

The core keeps endpoint 0. It answers the standard device requests, GET_STATUS, GET_INTERFACE and SET_INTERFACE. It stalls the other standard interface requests without a data stage. `control` gets the IN requests the core leaves (class, vendor, a HID report descriptor), the class and vendor requests without a data stage, and the class requests with a data stage to interface 0. A negative return stalls, and so does 0 for an IN request. IN requests and requests without a data stage stall before SET_CONFIGURATION. Vendor request 0x40 to the device (type 0x40) stays Apple's. A vendor read from the device (type 0xc0) that `control` refuses goes to Apple and Developer Tools. Both `control` and `event` run on Apple's USB device task between the host's packets, and they return without waiting. The stack there is Apple's. Keep buffers static. Screens and the player belong to the UI task: `control`, `event` and a transfer's `done` hand that work over with [`rv_ui_post`](ui.md#timers).

| Limit | |
|---|---|
| Descriptors | `RV_USB_DESCRIPTOR_BYTES` (247); endpoint descriptors of 7 bytes, or 9 as in the Audio 1.0 and MIDI 1.0 classes (API 2.38) |
| Interfaces | 4 |
| Strings | 8 ASCII strings, at index `RV_USB_STRING_FIRST` (0x10) and up |
| Control IN reply | 255 bytes |
| Control OUT data stage | 64 bytes, class requests to interface 0 |
| Packets | bulk 512 bytes, interrupt 64, isochronous 1023 with bInterval 4 |
| Transfer | 1 to 512 bytes; OUT data in whole packets and whole 32-byte cache lines |

### Isochronous OUT

An isochronous endpoint on `RV_USB_EP_02` streams into `iso_ring`, an `rv_pcm_ring` of four-byte frames (`rv_pcm.h`). A packet's last bytes after its whole frames are dropped. The interface's alternates with the endpoint start the stream, and alternate 0 stops it. The core takes each packet in its interrupt handler and arms the next, so no extension code runs in an interrupt. A packet that finds the ring short of room is dropped. Allocate the ring's `frames` before `rv_usb_open`: it returns `RV_BAD_ARGUMENT` unless `frames` is set and `size` is a power of two that holds at least one packet. Keep the ring unchanged until `rv_usb_close` returns.

Use the ring as a PCM source with `RV_PCM_FOLLOW` and the output follows the computer's clock: see [PCM output](pcm.md). Declare the endpoint adaptive (`bmAttributes` 9), with one isochronous endpoint: Apple's controller takes one.

### Transfers

A transfer is an `rv_usb_transfer` the extension owns. `rv_usb_submit` queues it behind the others of its endpoint. The core's USB worker task calls `done` when it ends, with `result` and `actual`. A transfer that meets a disconnect ends with `RV_NOT_BOUND`. `rv_usb_close` ends the queued transfers without `done`. `done` may submit again. The worker task has a stack of 8 KiB (API 2.38). Keep transfer-sized buffers static. `rv_usb_submit` returns `RV_BAD_ARGUMENT` for NULL data. While a transfer is queued, the worker checks it on every scheduler tick, so queue a transfer when there is data and not ahead of it.

## Example: media keys

```c
static uint8_t report[4] __attribute__((aligned(4)));
static struct rv_usb_transfer key;
static volatile uint8_t releasing; /* a press waits for its release */

static void key_done(struct rv_usb_transfer *t)
{
    if (t->result == RV_OK && (report[0] | report[1])) {
        report[0] = report[1] = 0; /* the release */
        if (rv_usb_submit(self, t) == RV_OK)
            return;
    }
    releasing = 0;
}

static void press(uint16_t usage) /* 0xcd Play/Pause, 0xb5 Next, 0xb6 Previous */
{
    if (key.busy || releasing)
        return;
    releasing = 1;
    report[0] = usage & 0xff;
    report[1] = usage >> 8;
    key = (struct rv_usb_transfer){.data = report, .bytes = 2, .endpoint = RV_USB_EP_83,
                                   .done = key_done};
    if (rv_usb_submit(self, &key) != RV_OK)
        releasing = 0;
}
```

Set `releasing` to 0 after `rv_usb_close`: a key that was queued ends without `key_done`.

USB Audio In in the extensions repository hosts a USB Audio 2.0 output with these keys.
