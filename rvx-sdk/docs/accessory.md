# Accessories

`rv_accessory.h` connects an extension to an accessory on the USB cable: a car stereo, a home receiver, a dock or a device of the developer's own. The accessory exchanges messages with the iPod in Apple's HID reports. The extension implements the protocol, such as iAP2 or a protocol of its own. The core owns the USB connection, the HID interface, the descriptors and Apple's digital audio switch.

## Session

Set `api = "2.33"` or later in `manifest.toml` to open a session and read its status.

| Call | Does | Task |
|---|---|---|
| `rv_accessory_capabilities` | The `RV_ACCESSORY_HAS_*` bits of this core | any |
| `rv_accessory_open` | Opens the session with a config, callbacks and an argument | UI |
| `rv_accessory_close` | Ends the session | UI |
| `rv_accessory_send` | Queues one message of up to 1024 bytes | any but USB |
| `rv_accessory_audio` | Switches Apple's USB digital audio on at 44100 or 48000 Hz, or off | UI |
| `rv_accessory_claim_tx` | Drops Apple's iAP sends, or lets them through again | any |
| `rv_accessory_reconnect` | Restarts the USB connection, as a replug does | UI |
| `rv_accessory_status` | Active, speed, largest report, audio, sample rate, restart | any |

One extension holds the session at a time. A second extension's open returns `RV_ALREADY_BOUND`. The core closes the session when the extension stops, or when the module that holds its callbacks or argument unloads. The first open takes about 20.5 KiB of heap for the message and send buffers. It stays until the iPod restarts.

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

Each message and send belongs to the connection that was active when it started. After `RV_ACCESSORY_INACTIVE`, the messages of the earlier connection are dropped and its sends end with `RV_NOT_BOUND`, so nothing of a previous accessory reaches a new one.

`RV_ACCESSORY_CLAIM_TX` drops Apple's own iAP sends from the open. `rv_accessory_claim_tx` turns the drop on or off later, for a protocol that takes the link only once the accessory asks for it.

## Sharing the cable with Apple's iAP

An accessory that opens with a request of its own can share the cable with Apple's iAP1. The extension answers the request and takes the link. Without an answer the accessory falls back to iAP1. iAP2 accessories work this way: they send the iAP2 detect and wait for the same bytes back.

1. Open with a rule for the request and one for the protocol's messages, without `RV_ACCESSORY_CLAIM_TX`. Apple's iAP serves an iAP1 accessory.
2. When the request arrives, call `rv_accessory_claim_tx` with `on` 1 and answer it.
3. When the protocol stalls, call `rv_accessory_claim_tx` with `on` 0 and leave the request unanswered. A flag tells a UI timer to call `rv_accessory_reconnect`. The accessory enumerates again and speaks iAP1.

`passed` in the status counts the messages Apple's iAP received.

The iAP2 Accessories extension in RepriseOS/extensions serves iAP2 and iAP1 accessories this way.

## Callbacks

`event`, `received`, `sent` and `tick` run on the core's accessory task, with `arg` from `rv_accessory_open`. The task runs above the UI task and apart from the USB and audio tasks. A disk that spins up holds the UI task and leaves the accessory task running.

A callback may block briefly. `rv_alloc` and `rv_free` work in a callback. Screen and player services, `rv_accessory_audio` among them, belong on the UI task. A callback sets a flag, and a timer the extension started on the UI task with `rv_timer_start` acts on it.

| Event | When |
|---|---|
| `RV_ACCESSORY_ACTIVE` | The host selected the configuration with the HID interface. `value` is 1 at high speed. |
| `RV_ACCESSORY_INACTIVE` | The HID interface stopped: unplug, USB reset, another configuration, or a restart of the connection. Queued sends fail. |

`tick` runs every 20 ms (`RV_ACCESSORY_TICK_MS`) from `RV_ACCESSORY_ACTIVE` to `RV_ACCESSORY_INACTIVE`, with a millisecond clock for the connection. Protocol timers such as retransmits run there, beside the messages they time. Ticks pause while a send waits for the host to take its reports.

A computer selects the disk configuration, and no `RV_ACCESSORY_ACTIVE` follows.

## Identity and descriptors

| Config | The host sees |
|---|---|
| `RV_ACCESSORY_IDENTITY_IPOD` | Apple's descriptors |
| `RV_ACCESSORY_IDENTITY_IPHONE` | Product id 0x12a8, device release 7.01 and the product string "iPhone" |
| `RV_ACCESSORY_USB_210` | USB 2.10 and a BOS descriptor with the USB 2.0 extension capability, LPM off |
| `RV_ACCESSORY_ACCESSORY_ONLY` | One configuration with the HID and audio interfaces and no disk |
| `vendor` | Up to four answers to vendor IN requests (bmRequestType 0xc0), 30 bytes each |

A computer syncs with the iPod identity and with the disk configuration. Keep the other options for the hosts that need them.

When an option changes the descriptors and a cable is in, open and close restart the USB connection. `rv_accessory_reconnect` restarts it on request. The host sees a disconnect of half a second and enumerates again. A computer that selected the disk configuration keeps its connection; the options apply at the next plug.

## Status

| Field | Value |
|---|---|
| `active`, `high_speed`, `report_bytes` | The HID interface: active, its speed and its largest IN report |
| `restarting` | The core restarts the USB connection |
| `audio`, `sample_rate` | Digital audio is on, and the rate of its playback |
| `streaming`, `host_rate` | The host selected the audio interface's streaming setting, and the rate it set |
| `received`, `dropped`, `sent`, `failed` | Message and send counts for the session |
| `passed` | Messages Apple's iAP received during the session |

## Digital audio

`rv_accessory_audio` switches on Apple's USB audio interface, as an iAP1 accessory does after it authenticated for digital audio. The stock audio interface then streams playback to the host. Playback runs at 32, 44.1 or 48 kHz. A track at another rate plays resampled: 8 and 16 kHz at 32 kHz, 11.025 and 22.05 kHz at 44.1 kHz, 12 and 24 kHz at 48 kHz. While digital audio is on, `sample_rate` reports the rate of the playback. The extension tells the host that rate through its protocol. The host selects the streaming setting and sets its rate. The stock interface sends playback while `sample_rate` equals `host_rate`; otherwise it sends silence. `streaming` reports the host's selection, not the packets it takes. Digital audio stays on across `RV_ACCESSORY_INACTIVE` and a reconnect. Close switches it off.

## Example

`examples/accessory-echo` opens a session for messages that start with `FF 5A`, sends each one back and switches digital audio on while the interface is active.

## Outside the API

| Feature | Where it stands |
|---|---|
| Other USB classes and free-form descriptors | The known accessories need only Apple's HID and audio interfaces |
| Several sessions at once | One HID endpoint and one link |
| The dock's serial port | TODO: a second transport for iAP1 accessories on the serial pins |
| I2C | The bus serves the power controller and the audio codec; the dock has no I2C pins |
