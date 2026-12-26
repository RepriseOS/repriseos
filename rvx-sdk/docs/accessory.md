# Accessories

`rv_accessory.h` connects an extension to an accessory: a car stereo, a home receiver, a dock or a device of the developer's own. The accessory sits on the USB cable or on the dock connector's serial pins. The extension implements the protocol, such as iAP2 or a protocol of its own.

| Transport | The accessory sends |
|---|---|
| `RV_ACCESSORY_TRANSPORT_USB_HID` | Messages in Apple's HID reports. The core owns the USB connection, the HID interface, the descriptors and Apple's digital audio switch. |
| `RV_ACCESSORY_TRANSPORT_SERIAL` | iAP1 frames on the serial pins, shared with Apple's iAP |
| `RV_ACCESSORY_TRANSPORT_SERIAL_RAW` | Bytes of any protocol on the serial pins, for the extension alone |

## Session

Set `api = "2.38"` or later in `manifest.toml`. `rv_accessory_capabilities` tells which transports and options the core has.

| Call | Does | Task |
|---|---|---|
| `rv_accessory_capabilities` | The `RV_ACCESSORY_CAPABILITY_*` bits of this core | any |
| `rv_accessory_open` | Opens the session with a config, callbacks and an argument | UI |
| `rv_accessory_close` | Ends the session | UI |
| `rv_accessory_send` | Queues one message of up to 1024 bytes | any but USB and serial |
| `rv_accessory_audio_set` | Switches Apple's USB digital audio on at 44100 or 48000 Hz, or off | UI |
| `rv_accessory_tx_claim` | Drops Apple's iAP sends, or lets them through again | any |
| `rv_accessory_reconnect` | Restarts the USB connection, as a replug does, or the serial line | UI |
| `rv_accessory_power_set` | Switches the dock's 3.3 V accessory supply off or on | UI |
| `rv_accessory_status` | Active, speed, largest report, audio, sample rate, restart, line rate | any |

The USB cable and the serial pins have one session each. One extension may hold both. A second extension's open of a held transport returns `RV_ALREADY_BOUND`. `RV_ACCESSORY_TRANSPORT_SERIAL` and `RV_ACCESSORY_TRANSPORT_SERIAL_RAW` share the serial pins' session. The core closes a session when the extension stops, or when the module that holds its callbacks or argument unloads. The first USB open takes about 20.5 KiB of heap for the message and send buffers, and the first serial open about 13 KiB. Both stay until the iPod restarts.

## Reports and messages

Each report on Apple's HID interface holds a report id, a link control byte and a payload. A message spans one report or several. Apple's iAP1 uses these reports, and so do iAP2 and the extension's protocol.

The config's two `claims` pick the messages the extension receives. Each rule holds up to 8 bytes of `prefix` and `mask`. A message whose first payload bytes match a rule goes to `received`, with its continuation reports. Every other message goes to Apple's iAP, so iAP1 accessories keep working. A protocol of the extension's own picks a start that iAP1 never sends.

| Known messages | Start with |
|---|---|
| iAP1 packet | `FF 55`, then its length |
| iAP2 link packet | `FF 5A` |
| iAP2 detect | `FF 55 02 00 EE 10` |

| Limit | Value |
|---|---|
| Claimed message | 4096 bytes (`RV_ACCESSORY_MESSAGE_BYTES`). A message is dropped when its middle reports pass that size, and arrives cut to it when only its last report does |
| Waiting messages | 4; while all four wait, the report that filled the last one waits for its status stage |
| Send | 1024 bytes, 4 queued; `RV_CONFLICT` when the queue is full |

A message carries the zero padding of its last report. The protocol's own length field marks its end.

Apple's HID code splits a send into reports and waits for each. The accessory task delivers messages and sends in turn, so messages wait while a send waits for the host to take its reports. `sent` reports the result with the send's token: `RV_OK`, or `RV_NOT_BOUND` when the interface stopped first. After an unplug, a send fails at once until the USB task stops the interface. The accessory task sleeps a millisecond after each failed send, so the USB task gets its time.

Each message and send belongs to the connection that was active when it started. After `RV_ACCESSORY_EVENT_INACTIVE`, the messages of the earlier connection are dropped and its sends end with `RV_NOT_BOUND`, so nothing of a previous accessory reaches a new one.

`RV_ACCESSORY_FLAG_CLAIM_TX` drops Apple's own iAP sends from the open. `rv_accessory_tx_claim` turns the drop on or off later, for a protocol that takes the link only once the accessory asks for it.

## Sharing the cable with Apple's iAP

An accessory that opens with a request of its own can share the cable with Apple's iAP1. The extension answers the request and takes the link. Without an answer the accessory falls back to iAP1. iAP2 accessories work this way: they send the iAP2 detect and wait for the same bytes back.

1. Open with a rule for the request and one for the protocol's messages, without `RV_ACCESSORY_FLAG_CLAIM_TX`. Apple's iAP serves an iAP1 accessory.
2. When the request arrives, call `rv_accessory_tx_claim` with `on` 1 and answer it.
3. When the protocol stalls, call `rv_accessory_tx_claim` with `on` 0 and leave the request unanswered. Post the call of `rv_accessory_reconnect` to the UI task with `rv_ui_post`. The accessory enumerates again and speaks iAP1.

`passed` in the status counts the messages Apple's iAP received.

The iAP2 Accessories extension in RepriseOS/extensions serves iAP2 and iAP1 accessories this way.

## Serial pins

The dock connector's serial pins carry Apple's iAP for remotes, radio tuners, speaker docks and car adapters. Apple's iAP listens there all the time. Apple's autobaud locks on the accessory's first `FF` byte at 9600 to 57600 bits per second. Plugging an accessory in or out starts the autobaud again.

### iAP1 frames

An `RV_ACCESSORY_TRANSPORT_SERIAL` session splits the bytes into iAP1 frames:

| Bytes | Content |
|---|---|
| `FF 55` | Start. The `FF` is optional on the line. |
| `01` to `FF`, or `00` and a 16-bit length | Length of the payload |
| Payload | The lingo, the command and its data |
| Checksum | The bytes from the length to the checksum add up to 0 |

The claims see a frame from `FF`. A claimed frame goes to `received` whole, with its checksum, and the core adds an `FF` the line left out. Other frames with payloads of 2 to 512 bytes go to Apple's iAP. `passed` counts the frames Apple's iAP took. Bytes outside a frame are dropped, and so is a frame with a bad checksum. A pause of 250 ms, a line error or a new autobaud ends a frame.

An extension can serve a lingo or a command of its own while Apple's iAP serves the rest. This rule claims lingo `40` in frames with a one-byte length:

```c
{.length = 4, .prefix = {0xff, 0x55, 0x00, 0x40}, .mask = {0xff, 0xff, 0x00, 0xff}}
```

The first good frame starts the connection: `RV_ACCESSORY_EVENT_ACTIVE` carries the line's rate. The serial pins have no flow control. When all four messages wait, a claimed frame is dropped and `dropped` counts it. A message holds up to 2048 bytes (`RV_ACCESSORY_SERIAL_MESSAGE_BYTES`).

`rv_accessory_send` takes a whole frame with its checksum. Apple's sends and the extension's go out one after the other.

`config.serial.rate` 0 keeps Apple's autobaud. Another rate fixes the line at 8N1, and ACTIVE still waits for the first good frame. `RV_ACCESSORY_FLAG_CLAIM_TX` and `rv_accessory_tx_claim` drop Apple's serial iAP sends, as on USB.

### Raw bytes

An `RV_ACCESSORY_TRANSPORT_SERIAL_RAW` session takes the serial pins for a device of any protocol. Apple's iAP gets nothing while it is open, and its sends are dropped. The session needs no claims and no ID resistor.

`config.serial` sets the line: `rate` in bits per second and `format`. The format is 8N1, or bits for 7 data bits, even or odd parity and 2 stop bits. The UART reaches rates from 2930 to 750000 within 2 % over a frame, with gaps. Among the usual rates, 230400, 460800 and 500000 miss. Open returns `RV_UNSUPPORTED` for a rate it misses. Apple's autobaud stays off until close.

Apple's interrupt keeps received bytes in a 1 KiB ring until the core's reader takes them. At high rates a busy iPod can fill the ring. The bytes the ring holds are then lost without a count.

`RV_ACCESSORY_EVENT_ACTIVE` comes at open with the rate. Plugging an accessory in or out sends `RV_ACCESSORY_EVENT_INACTIVE` and a new `RV_ACCESSORY_EVENT_ACTIVE`. `received` gets the bytes that came in since its last call, in order. While all four messages wait, new bytes join the last one, up to 2048. When that is full too, bytes are lost, and `dropped` counts each run of up to 64 bytes. It also counts each overrun of the UART. `rv_accessory_send` writes bytes as they are. A message of more than about 10 ms goes out in pieces with short pauses between them.

### Accessory supply

Apple's iAP keeps the dock's 3.3 V accessory supply on. `rv_accessory_power_set` switches it off for a device with its own power, and on again. Apple's iAP can switch it on again when an accessory goes in or out, so an extension that keeps it off switches it off after each `RV_ACCESSORY_EVENT_ACTIVE`. Close switches it back on.

### What else differs from USB

| Call | On the serial pins |
|---|---|
| `rv_accessory_audio_set` | `RV_UNSUPPORTED`; audio leaves through the line-out pins |
| `rv_accessory_reconnect` | Ends the connection with INACTIVE. Autobaud locks on the accessory's next `FF`; a fixed line starts again at once |
| identity, `RV_ACCESSORY_FLAG_USB_210`, `RV_ACCESSORY_FLAG_ACCESSORY_ONLY`, `RV_ACCESSORY_FLAG_SWITCH_ON_VENDOR`, `vendor` | `RV_BAD_ARGUMENT` |

## Callbacks

`event`, `received`, `sent` and `tick` run on the session's accessory task, with `arg` from `rv_accessory_open`. The USB and the serial session each have one. The tasks run below the UI task and apart from the USB, serial and audio tasks. A busy UI task holds them back. An extension with both sessions gets callbacks on both tasks at once. A disk that spins up holds the UI task and leaves the accessory tasks running.

Set `struct_size` in the callbacks to `sizeof(struct rv_accessory_callbacks)`. A callback may be `NULL`.

An accessory task has a stack of 8 KiB. A callback and the calls it makes may use 4 KiB of it. `rv_log_write` holds a line of 512 bytes there while it runs. Keep a buffer the size of a message static, or take it from `rv_alloc`.

A callback may block briefly. `rv_alloc` and `rv_free` work in a callback. Screen and player services, `rv_accessory_audio_set` among them, belong on the UI task. A callback hands that work to the UI task with [`rv_ui_post`](ui.md#timers).

| Event | When |
|---|---|
| `RV_ACCESSORY_EVENT_ACTIVE` | USB: the host selected the configuration with the HID interface, and `value` is 1 at high speed. Serial: the first good frame came in, or a raw session started, and `value` is the line's rate. |
| `RV_ACCESSORY_EVENT_INACTIVE` | USB: the HID interface stopped: unplug, USB reset, another configuration, or a restart of the connection. Serial: an accessory went in or out, or the line restarted. Queued sends fail. |

`tick` runs every 20 ms (`RV_ACCESSORY_TICK_MS`) from `RV_ACCESSORY_EVENT_ACTIVE` to `RV_ACCESSORY_EVENT_INACTIVE`, with a millisecond clock for the connection. Protocol timers such as retransmits run there, beside the messages they time. Ticks pause while a send waits for the host to take its reports.

A computer selects the disk configuration, and no `RV_ACCESSORY_EVENT_ACTIVE` follows.

## Identity and descriptors

| Config | The host sees |
|---|---|
| `RV_ACCESSORY_IDENTITY_IPOD` | Apple's descriptors |
| `RV_ACCESSORY_IDENTITY_IPHONE` | Product id 0x12a8, device release 7.01 and the product string "iPhone" |
| `RV_ACCESSORY_FLAG_USB_210` | USB 2.10 and a BOS descriptor with the USB 2.0 extension capability, LPM off |
| `RV_ACCESSORY_FLAG_ACCESSORY_ONLY` | One configuration with the HID and audio interfaces and no disk |
| `RV_ACCESSORY_FLAG_SWITCH_ON_VENDOR` | Apple's configurations, and `RV_ACCESSORY_FLAG_ACCESSORY_ONLY` once the host sent one of the `vendor` requests |
| `vendor` | Up to four answers to vendor IN requests (bmRequestType 0xc0), 30 bytes each |

A computer syncs with the iPod identity and with the disk configuration. Keep the other options for the hosts that need them.

When an option changes the descriptors and a cable is in, open and close restart the USB connection. `rv_accessory_reconnect` restarts it on request. The host sees a disconnect of half a second and enumerates again. A computer that selected the disk configuration keeps its connection; the options apply at the next plug.

Some cars select the disk configuration first and then send a vendor request that asks for a phone. `RV_ACCESSORY_FLAG_SWITCH_ON_VENDOR` serves these cars. A computer that never sends the request gets the disk as usual. A host that sends one of the `vendor` requests gets its answer. The core restarts the USB connection 0.3 seconds later, and the iPod offers the HID and audio configuration alone. It stays that way until the cable goes, also across `rv_accessory_reconnect`. A host that selects the HID configuration within the 0.3 seconds keeps its connection.

With the flag, the iPod enters disk mode at the computer's first disk command. An extension that picks the USB connection gets `RV_USB_EVENT_COMPUTER` at that command instead, see [usb.md](usb.md). A connected USB function keeps its connection when the host sends a `vendor` request. In a car that gets the switch, Now Playing stays up.

Close restarts the USB connection after a switch, and the iPod offers the disk again. An open within half a second of a close during the switch can return `RV_CONFLICT`.

Set the flag when `rv_accessory_capabilities` has `RV_ACCESSORY_CAPABILITY_SWITCH_ON_VENDOR`. A core without it refuses the open with `RV_UNSUPPORTED`.

## Status

Set `struct_size` to `sizeof(struct rv_accessory_status)` before the call. The core writes at most that many bytes.

| Field | Value |
|---|---|
| `active`, `high_speed`, `report_bytes` | The HID interface: active, its speed and its largest IN report |
| `restarting` | The core restarts the USB connection |
| `audio`, `sample_rate` | Digital audio is on, and the rate of its playback |
| `streaming`, `host_rate` | The host selected the audio interface's streaming setting, and the rate it set |
| `received`, `dropped`, `sent`, `failed` | Message and send counts for the session |
| `passed` | Messages Apple's iAP received during the session |
| `transport` | The session's `rv_accessory_transport` |
| `rate` | The serial line's rate in Hz, from the last good frame; 0 on USB and before the first connection |
| `message_bytes`, `send_bytes` | The longest message the session receives and sends |

## Digital audio

`rv_accessory_audio_set` switches on Apple's USB audio interface, as an iAP1 accessory does after it authenticated for digital audio. The stock audio interface then streams playback to the host. Playback runs at 32, 44.1 or 48 kHz. A track at another rate plays resampled: 8 and 16 kHz at 32 kHz, 11.025 and 22.05 kHz at 44.1 kHz, 12 and 24 kHz at 48 kHz. While digital audio is on, `sample_rate` reports the rate of the playback. The extension tells the host that rate through its protocol. The host selects the streaming setting and sets its rate. The stock interface sends playback while `sample_rate` equals `host_rate`; otherwise it sends silence. `streaming` reports the host's selection, not the packets it takes. Digital audio stays on across `RV_ACCESSORY_EVENT_INACTIVE` and a reconnect. Close switches it off.

## Example

`examples/accessory-echo` opens a session for messages that start with `FF 5A`, sends each one back and switches digital audio on while the interface is active.

`examples/accessory-serial-echo` sends iAP1 frames of lingo `40` on the serial pins back and leaves the other frames to Apple. `examples/accessory-serial-raw` holds the serial pins at 115200 8N1 and sends every byte back.

## Outside the API

| Feature | Where it stands |
|---|---|
| Other USB classes and free-form descriptors | The known accessories need only Apple's HID and audio interfaces |
| Several sessions on one transport | One HID endpoint, one serial line |
| Serial flow control | The dock has no RTS or CTS pins |
| I2C | The bus serves the power controller and the audio codec; the dock has no I2C pins |
