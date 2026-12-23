# Accessories

`rv_accessory.h` (API 2.32) connects an extension to an accessory on the dock connector, such as a car head unit that speaks iAP2 over USB. The extension implements the protocol. The core owns the USB connection, the HID interface, the descriptors and Apple's digital audio switch.

## Session

| Call | Does | Task |
|---|---|---|
| `rv_accessory_capabilities` | The `RV_ACCESSORY_HAS_*` bits of this core | any |
| `rv_accessory_open` | Opens the session with a config, callbacks and an argument | UI |
| `rv_accessory_close` | Ends the session | UI |
| `rv_accessory_send` | Queues one message of up to 1024 bytes | any but USB |
| `rv_accessory_audio` | Switches Apple's USB digital audio on at 44100 or 48000 Hz, or off | UI |
| `rv_accessory_status` | Active, speed, largest report, audio, sample rate, restart | any |

One extension holds the session at a time. A second extension's open returns `RV_ALREADY_BOUND`. The core closes the session when the extension stops, or when the module that holds its callbacks or argument unloads. The first open takes about 12.5 KiB of heap for the message and send buffers. It stays until the iPod restarts.

## Reports and messages

Apple's HID interface carries iAP for iAP1 and iAP2 alike. Each report holds a report id, a link control byte and a payload. A message spans one report or several.

The config's `prefix`, `mask` and `claim_length` pick the messages the extension receives. A message whose first payload bytes match goes to `received`, with its continuation reports. Every other message goes to Apple's iAP, so iAP1 docks and stereos keep working. An iAP2 link packet starts with `FF 5A`.

| Limit | Value |
|---|---|
| Claimed message | 2048 bytes; a longer one is dropped |
| Waiting messages | 4; while all four wait, the report that filled the last one waits for its status stage |
| Send | 1024 bytes, 4 queued; `RV_CONFLICT` when the queue is full |

A message carries the zero padding of its last report. The protocol's own length field marks its end.

Apple's HID code splits a send into reports and waits for each. The accessory task delivers messages and sends in turn, so messages wait while a send waits for the host to take its reports. `sent` reports the result with the send's token: `RV_OK`, or `RV_NOT_BOUND` when the interface stopped first.

Each message and send belongs to the connection that was active when it started. After `RV_ACCESSORY_INACTIVE`, the messages of the earlier connection are dropped and its sends end with `RV_NOT_BOUND`, so nothing of a previous car reaches a new one.

`RV_ACCESSORY_CLAIM_TX` drops Apple's own iAP sends while the session is open. Set it for a protocol that owns the link, such as iAP2.

## Callbacks

`event`, `received` and `sent` run on the core's accessory task, with `arg` from `rv_accessory_open`. The task runs above the UI task and apart from the USB and audio tasks. A disk that spins up holds the UI task and leaves the accessory task running.

A callback may block briefly. Screen and player services, `rv_accessory_audio` among them, belong on the UI task. A callback sets a flag, and a timer the extension started on the UI task with `rv_timer_start` acts on it.

| Event | When |
|---|---|
| `RV_ACCESSORY_ACTIVE` | The host selected the configuration with the HID interface. `value` is 1 at high speed. |
| `RV_ACCESSORY_INACTIVE` | The HID interface stopped: unplug, USB reset, another configuration, or a restart of the connection. Queued sends fail. |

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

When an option changes the descriptors and a cable is in, open and close restart the USB connection. The host sees a disconnect of half a second and enumerates again. A computer that selected the disk configuration keeps its connection; the options apply at the next plug.

## Status

| Field | Value |
|---|---|
| `active`, `high_speed`, `report_bytes` | The HID interface: active, its speed and its largest IN report |
| `restarting` | The core restarts the USB connection |
| `audio`, `sample_rate` | Digital audio as `rv_accessory_audio` set it |
| `streaming`, `host_rate` | The host selected the audio interface's streaming setting, and the rate it set |
| `received`, `dropped`, `sent`, `failed` | Message and send counts for the session |

## Digital audio

`rv_accessory_audio` switches Apple's USB audio interface as an iAP1 accessory does after it authenticated for digital audio. The stock audio interface then streams playback to the host. The extension tells the host the rate through its protocol. The host selects the streaming setting and sets its rate. The stock interface sends playback while the rate `rv_accessory_audio` set equals `host_rate`; otherwise it sends silence. `streaming` reports the host's selection, not the packets it takes. Digital audio stays on across `RV_ACCESSORY_INACTIVE` and a reconnect. Close switches it off.

## Example

`examples/accessory-echo` opens a session for messages that start with `FF 5A`, sends each one back and switches digital audio on while the interface is active.

## Outside the API

| Feature | Where it stands |
|---|---|
| Other USB classes and free-form descriptors | Cars need only Apple's HID and audio interfaces |
| Several sessions at once | One HID endpoint and one link |
| The dock's serial port | TODO: a second transport for iAP1 accessories on the serial pins |
| I2C | The bus serves the power controller and the audio codec; the dock has no I2C pins |
