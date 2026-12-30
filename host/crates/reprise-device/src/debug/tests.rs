// SPDX-License-Identifier: GPL-3.0-only

use super::{
    protocol::{encode, *},
    screen::SELECTED_TEXT_VIEW,
    *,
};
use std::{cell::RefCell, collections::VecDeque, rc::Rc};

type Request = (u8, u8, u16, u16, usize);

#[derive(Default)]
struct Device {
    info: Vec<u8>,
    /// Readable regions: base address and contents.
    memory: Vec<(u32, Vec<u8>)>,
    screens: VecDeque<Vec<u8>>,
    /// Replies to other IN requests, by request.
    replies: Vec<(u8, Vec<u8>)>,
    requests: Vec<Request>,
    fail_requests: Vec<usize>,
    /// OUT requests the device stalls.
    stall: Vec<u8>,
}

#[derive(Clone, Default)]
struct Fake(Rc<RefCell<Device>>);

impl Fake {
    fn new(info: Vec<u8>) -> Self {
        let fake = Self::default();
        fake.0.borrow_mut().info = info;
        fake
    }

    fn reply(&self, request: u8, bytes: Vec<u8>) {
        self.0.borrow_mut().replies.push((request, bytes));
    }

    fn map(&self, base: u32, bytes: Vec<u8>) {
        self.0.borrow_mut().memory.push((base, bytes));
    }

    fn debugger(&self) -> Debugger {
        let debugger = Debugger::with_transport(Box::new(self.clone())).unwrap();
        self.0.borrow_mut().requests.clear();
        debugger
    }

    fn requests(&self, request: u8) -> Vec<Request> {
        let device = self.0.borrow();
        device
            .requests
            .iter()
            .copied()
            .filter(|r| r.1 == request)
            .collect()
    }
}

impl Transport for Fake {
    fn read(&mut self, ty: u8, req: u8, val: u16, idx: u16, data: &mut [u8]) -> Result<usize> {
        let mut device = self.0.borrow_mut();
        device.requests.push((ty, req, val, idx, data.len()));
        if device.fail_requests.contains(&device.requests.len()) {
            return Err(invalid("injected read failure"));
        }
        assert_eq!(ty, VENDOR_IN);
        let reply = match req {
            INFO if device.info.is_empty() => {
                return Err(crate::Error::Usb {
                    operation: "debug request",
                    source: rusb::Error::Pipe,
                })
            }
            INFO => device.info.clone(),
            READ => {
                let address = u32::from(val) | u32::from(idx) << 16;
                let found = device
                    .memory
                    .iter()
                    .enumerate()
                    .find_map(|(i, (base, bytes))| {
                        Some((
                            i,
                            bytes.get(address.checked_sub(*base)? as usize..)?.to_vec(),
                        ))
                    });
                match found {
                    Some((i, bytes)) => {
                        let base = device.memory[i].0;
                        if device.memory[i + 1..]
                            .iter()
                            .any(|(other, _)| *other == base)
                        {
                            device.memory.remove(i);
                        }
                        bytes
                    }
                    None => {
                        return Err(crate::Error::Usb {
                            operation: "debug request",
                            source: rusb::Error::Pipe,
                        })
                    }
                }
            }
            SCREEN_DATA => device.screens.pop_front().expect("Unexpected SCREEN_DATA"),
            other => {
                let index = device
                    .replies
                    .iter()
                    .position(|(request, _)| *request == other)
                    .unwrap_or_else(|| panic!("Unexpected IN request {other:#x}"));
                let reply = device.replies[index].1.clone();
                if device.replies[index + 1..]
                    .iter()
                    .any(|(request, _)| *request == other)
                {
                    device.replies.remove(index);
                }
                reply
            }
        };
        let n = reply.len().min(data.len());
        data[..n].copy_from_slice(&reply[..n]);
        Ok(n)
    }

    fn write(&mut self, ty: u8, req: u8, val: u16, idx: u16, data: &[u8]) -> Result<usize> {
        assert_eq!(ty, VENDOR_OUT);
        let mut device = self.0.borrow_mut();
        device.requests.push((ty, req, val, idx, data.len()));
        if device.fail_requests.contains(&device.requests.len()) {
            return Err(invalid("injected write failure"));
        }
        if device.stall.contains(&req) {
            return Err(crate::Error::Usb {
                operation: "debug request",
                source: rusb::Error::Pipe,
            });
        }
        Ok(data.len())
    }
}

fn put16(b: &mut [u8], at: usize, v: u16) {
    b[at..at + 2].copy_from_slice(&v.to_le_bytes());
}

fn put32(b: &mut [u8], at: usize, v: u32) {
    b[at..at + 4].copy_from_slice(&v.to_le_bytes());
}

#[test]
fn info_reply_is_parsed_and_checked() {
    let mut b = encode::info(512);
    for (at, v) in [
        (8, 0x0205),
        (12, 42),
        (24, 20 << 20),
        (28, 3 << 20),
        (32, 0x0800_1000),
    ] {
        put32(&mut b, at, v);
    }
    for (i, v) in [0, 4, 8, 0x2c, 0x30, 0x34].into_iter().enumerate() {
        put16(&mut b, 36 + i * 2, v);
    }
    assert_eq!(
        Info::parse(&b).unwrap(),
        Info {
            version: PROTOCOL_VERSION,
            firmware_id: 0x0205,
            core_build: 42,
            max_transfer: 512,
            display_base: 0x3890_0000,
            heap_total: 20 << 20,
            heap_free: 3 << 20,
            extensions: 0x0800_1000,
            record: RecordLayout {
                next: 0,
                owner: 4,
                file: 8,
                live: 0x2c,
                peak: 0x30,
                failure: 0x34,
            },
            clock_hz: 1_000_000,
            disk_mode: false,
            disk_busy: None,
            recording_timeline: false,
        }
    );
    put32(&mut b, 56, 1);
    assert!(Info::parse(&b).unwrap().disk_mode);

    let mut bad_magic = encode::info(512);
    bad_magic[0] = b'X';
    let mut bad_version = encode::info(512);
    put16(&mut bad_version, 4, PROTOCOL_VERSION + 1);
    for (reply, message) in [
        (Vec::new(), "turn on Debugging"),
        (bad_magic, "turn on Debugging"),
        (
            encode::info(512)[..INFO_SIZE - 1].to_vec(),
            "turn on Debugging",
        ),
        (bad_version, "protocol 3"),
        (encode::info(32), "Implausible transfer limit"),
        (encode::info(0x10001), "Implausible transfer limit"),
    ] {
        let error = Debugger::with_transport(Box::new(Fake::new(reply)))
            .err()
            .unwrap()
            .to_string();
        assert!(error.contains(message), "{error}");
    }
}

#[test]
fn reads_are_split_at_the_transfer_limit() {
    let fake = Fake::new(encode::info(64));
    let bytes: Vec<u8> = (0..150).map(|i| i as u8).collect();
    fake.map(0x0801_fff0, bytes.clone());
    let mut debugger = fake.debugger();

    assert_eq!(debugger.read(0x0801_fff0, 150).unwrap(), bytes);
    assert_eq!(
        fake.requests(READ),
        [
            (VENDOR_IN, READ, 0xfff0, 0x0801, 64),
            (VENDOR_IN, READ, 0x0030, 0x0802, 64),
            (VENDOR_IN, READ, 0x0070, 0x0802, 22),
        ]
    );
    assert_eq!(debugger.read_u32(0x0801_fff4).unwrap(), 0x0706_0504);

    let error = debugger.read(0x0801_fff0, 151).unwrap_err().to_string();
    assert!(error.contains("0x08020070: 22 of 23 bytes"), "{error}");
    let error = debugger.read(0x0900_0000, 4).unwrap_err().to_string();
    assert!(
        error.contains("0x09000000: USB debug request: Pipe error"),
        "{error}"
    );
}

#[test]
fn writes_set_the_address_then_send_one_word_per_request() {
    let fake = Fake::new(encode::info(64));
    let mut debugger = fake.debugger();

    debugger
        .write(0x0800_0004, &[1, 2, 3, 4, 5, 6, 7, 8])
        .unwrap();
    assert_eq!(
        fake.0.borrow().requests,
        [
            (VENDOR_OUT, SET_ADDRESS, 0x0004, 0x0800, 0),
            (VENDOR_OUT, WRITE32, 0x0201, 0x0403, 0),
            (VENDOR_OUT, WRITE32, 0x0605, 0x0807, 0),
        ]
    );

    fake.0.borrow_mut().requests.clear();
    assert!(debugger.write(0x0800_0002, &[0; 4]).is_err());
    assert!(debugger.write(0x0800_0000, &[0; 6]).is_err());
    assert!(fake.0.borrow().requests.is_empty());
}

#[test]
fn metrics_and_recordings_use_the_device_units() {
    let fake = Fake::new(encode::info(64));
    fake.reply(
        METRICS,
        words(&[
            1, 30, 12000, 35, 108, 7000, 5000, 300, 88200, 176400, 7, 2, 0, 1, 44100,
        ]),
    );
    fake.reply(RECORDING, words(&[3, 120, 10, 20, 30, 60, 8, 2, 11]));
    let mut debugger = fake.debugger();
    let m = debugger.metrics().unwrap();
    assert_eq!(
        (m.fps, m.audio_percent, m.buffered_ms, m.underruns),
        (30, Some(50), Some(500), 7)
    );
    let r = debugger.recording().unwrap();
    assert_eq!(
        (r.state.as_str(), r.levels, r.minimum_percent),
        ("complete", Some([10, 20, 30, 60]), Some(8))
    );
    let bad = Fake::new(encode::info(64));
    bad.reply(METRICS, vec![0; 56]);
    bad.reply(RECORDING, words(&[9; 9]));
    assert!(bad.debugger().metrics().is_err());
    assert!(bad.debugger().recording().is_err());
}

#[test]
fn diagnosis_reads_tasks_and_lock_owners_without_ui_requests() {
    use super::symbols::*;
    let fake = Fake::new(wheel_info());
    fake.map(ADDR_KERNEL_TASK_COUNT, words(&[1]));
    fake.map(ADDR_KERNEL_CURRENT_TASK, words(&[ADDR_KERNEL_TASKS]));
    let mut tasks = vec![0; KERNEL_TASK_BYTES * 2];
    let t = &mut tasks[KERNEL_TASK_BYTES..];
    put32(t, KERNEL_TASK_STACK, 100);
    put32(t, KERNEL_TASK_STACK_BYTES, 256);
    put32(t, KERNEL_TASK_CONTEXT, 200);
    put32(
        t,
        KERNEL_TASK_STATUS,
        KERNEL_TASK_STATUS_WAIT_RESOURCE as u32,
    );
    fake.map(ADDR_KERNEL_TASKS, tasks);
    for address in [
        ADDR_FAT_LOCK_RESOURCE,
        ADDR_AUDIO_DECODE_LOCK,
        ADDR_AUDIO_DECODE_PENDING_LOCK,
    ] {
        fake.map(address, words(&[0]));
    }
    for id in [
        KERNEL_RESOURCE_CPU_SPEED,
        KERNEL_RESOURCE_I2C0,
        KERNEL_RESOURCE_PMU,
    ] {
        let mut r = vec![0; KERNEL_RESOURCE_BYTES];
        put32(&mut r, KERNEL_RESOURCE_OWNER, ADDR_KERNEL_TASKS);
        put32(
            &mut r,
            KERNEL_RESOURCE_WAITERS,
            ADDR_KERNEL_TASKS + KERNEL_TASK_BYTES as u32,
        );
        fake.map(
            ADDR_KERNEL_RESOURCES + (id * KERNEL_RESOURCE_BYTES) as u32,
            r,
        );
    }
    let d = fake.debugger().diagnose().unwrap();
    assert_eq!(d.tasks[0].states, ["resource"]);
    assert_eq!(d.tasks[0].saved_sp, Some(200));
    assert_eq!(
        (d.resources[0].owner, d.resources[0].first_waiter),
        (Some(0), Some(1))
    );
    assert!(fake.0.borrow().requests.iter().all(|r| r.1 == READ));
}

fn wheel_info() -> Vec<u8> {
    let mut info = encode::info(64);
    let firmware = u32::from_str_radix(
        &crate::firmware::current().inputs["osos.bin"].sha256[..8],
        16,
    )
    .unwrap();
    put32(&mut info, 8, firmware);
    info
}

fn wheel(position: u32, reported: u32, pending: bool) -> Vec<u8> {
    let mut b = vec![0; WHEEL_STATE_REPORTED_POSITION + 4];
    put32(&mut b, WHEEL_STATE_POSITION, position);
    put32(&mut b, WHEEL_STATE_REPORTED_POSITION, reported);
    b[WHEEL_STATE_NOTIFY_PENDING] = u8::from(pending);
    b
}

#[test]
fn scroll_waits_for_new_motion_and_ui_consumption_before_lifting() {
    let fake = Fake::new(wheel_info());
    for state in [
        wheel(0, 0, false), // before injection
        wheel(0, 0, false), // wheel task has not processed the touch
        wheel(8, 0, true),  // UI has not consumed the motion
        wheel(8, 8, true),  // notification has not cleared
        wheel(8, 8, false),
    ] {
        fake.map(ADDR_WHEEL_STATE, state);
    }
    let mut debugger = fake.debugger();
    debugger.scroll(1).unwrap();
    assert_eq!(fake.requests(READ).len(), 5);
    let requests = fake.0.borrow();
    assert_eq!(
        requests.requests.last(),
        Some(&(VENDOR_OUT, INPUT, INPUT_LIFT, 0, 0))
    );
    assert_eq!(
        fake.requests(INPUT),
        [
            (VENDOR_OUT, INPUT, INPUT_TOUCH, 0, 0),
            (VENDOR_OUT, INPUT, INPUT_TOUCH, 8, 0),
            (VENDOR_OUT, INPUT, INPUT_LIFT, 0, 0),
        ]
    );
}

#[test]
fn scroll_lifts_and_reports_unconsumed_motion() {
    let fake = Fake::new(wheel_info());
    fake.map(ADDR_WHEEL_STATE, wheel(0, 0, false));
    let mut debugger = fake.debugger();
    let error = debugger.scroll(1).unwrap_err().to_string();
    assert!(error.contains("did not consume"), "{error}");
    assert_eq!(
        fake.requests(INPUT).last(),
        Some(&(VENDOR_OUT, INPUT, INPUT_LIFT, 0, 0))
    );
}

#[test]
fn scroll_rejects_unknown_firmware_before_injecting() {
    let fake = Fake::new(encode::info(64));
    let mut debugger = fake.debugger();
    assert!(debugger.scroll(1).is_err());
    assert!(fake.0.borrow().requests.is_empty());
}

#[test]
fn screen_waits_for_the_capture_and_describes_it() {
    let fake = Fake::new(encode::info(512));
    let text = |text: &str, top, left, right, view_class| DrawnText {
        text: text.into(),
        top,
        left,
        bottom: top + 21,
        right,
        color: 0,
        view_class,
    };
    let mut pending = encode::screen(&[]);
    put16(&mut pending, 4, 0);
    let captured = encode::screen(&[
        text("Settings", 2, 6, 113, 1),
        text("About", 23, 5, 154, 1),
        text("Shuffle", 48, 5, 154, SELECTED_TEXT_VIEW),
        text("Off", 48, 107, 154, 1),
    ]);
    fake.0.borrow_mut().screens.extend([pending, captured]);
    let mut debugger = fake.debugger();

    let screen = debugger.screen().unwrap();
    assert_eq!(fake.requests(SCREEN), [(VENDOR_OUT, SCREEN, 0, 0, 0)]);
    assert_eq!(fake.requests(SCREEN_DATA).len(), 2);
    assert_eq!((screen.state, screen.title.as_str()), ("list", "Settings"));
    assert_eq!(screen.selected, Some(1));
    assert_eq!(
        screen.rows[1],
        Row {
            index: 1,
            label: "Shuffle".into(),
            value: Some("Off".into()),
            selected: true,
        }
    );

    let mut bad = encode::screen(&[text("Settings", 2, 6, 113, 1)]);
    put32(&mut bad, 8, 13);
    fake.0.borrow_mut().screens.push_back(bad);
    assert!(debugger.screen().is_err());
}

#[test]
fn heap_walks_the_extension_records() {
    const HEAD: u32 = 0x0800_1000;
    let mut info = encode::info(512);
    for (at, v) in [(24, 0x0140_0000), (28, 0x0030_0000), (32, HEAD)] {
        put32(&mut info, at, v);
    }
    for (i, v) in [0, 4, 8, 0x2c, 0x30, 0x34].into_iter().enumerate() {
        put16(&mut info, 36 + i * 2, v);
    }
    let record = |next: u32, owner: u32, file: &str, live: u32, peak: u32, failure: u8| {
        let mut b = vec![0; 0x38];
        for (at, v) in [(0, next), (4, owner), (0x2c, live), (0x30, peak)] {
            put32(&mut b, at, v);
        }
        b[8..8 + file.len()].copy_from_slice(file.as_bytes());
        b[0x34] = failure;
        b
    };
    let fake = Fake::new(info);
    fake.map(HEAD, 0x0800_2000u32.to_le_bytes().to_vec());
    fake.map(
        0x0800_2000,
        record(0x0800_3000, 1, "usb-debug", 4096, 8192, 0),
    );
    fake.map(0x0800_3000, record(0, 2, &"x".repeat(33), 0, 512, 3));
    let mut debugger = fake.debugger();

    let heap = debugger.heap().unwrap();
    assert_eq!(fake.requests(INFO).len(), 1);
    assert_eq!(
        fake.requests(READ),
        [
            (VENDOR_IN, READ, 0x1000, 0x0800, 4),
            (VENDOR_IN, READ, 0x2000, 0x0800, 0x38),
            (VENDOR_IN, READ, 0x3000, 0x0800, 0x38),
        ]
    );
    assert_eq!(
        heap,
        HeapReport {
            total: 0x0140_0000,
            free: 0x0030_0000,
            extensions: vec![
                ExtensionHeap {
                    file: "usb-debug".into(),
                    owner: 1,
                    live: 4096,
                    peak: 8192,
                    failure: 0,
                },
                ExtensionHeap {
                    file: "x".repeat(33),
                    owner: 2,
                    live: 0,
                    peak: 512,
                    failure: 3,
                },
            ],
        }
    );

    put32(&mut fake.0.borrow_mut().info, 32, 0);
    assert!(debugger.heap().unwrap().extensions.is_empty());
    assert_eq!(fake.requests(READ).len(), 3);
}

fn words(values: &[u32]) -> Vec<u8> {
    values.iter().flat_map(|v| v.to_le_bytes()).collect()
}

#[test]
fn samples_carry_their_time() {
    let mut b = words(&[2, 5]);
    b.extend(words(&[
        0x0800_1000,
        0x0800_2000,
        100,
        0x0800_1004,
        0x0800_2004,
        110,
    ]));
    let (samples, dropped) = parse_samples(&b).unwrap();
    assert_eq!(dropped, 5);
    assert_eq!(
        samples[1],
        Sample {
            pc: 0x0800_1004,
            lr: 0x0800_2004,
            time: 110
        }
    );
    assert!(parse_samples(&b[..b.len() - 1]).is_err());
}

#[test]
fn instruments_parse_and_send_their_arguments() {
    let fake = Fake::new(encode::info(512));
    fake.reply(CLOCK, words(&[123_456]));
    fake.reply(BOOT, words(&[2_000_000, 0, 2_400_000, 7, 8]));
    fake.reply(HEAP_STATS, words(&[10, 300, 200, 400, 20 << 20]));
    fake.reply(
        STACK,
        words(&[0x0900_0000, 0x2_0000, 0x0901_f000, 0x0901_e000]),
    );
    let mut debugger = fake.debugger();

    assert_eq!(debugger.clock().unwrap(), 123_456);
    let boot = debugger.boot_times().unwrap();
    assert_eq!(
        (
            boot.entry,
            boot.first_idle,
            boot.flush_at_boot,
            boot.flush_written
        ),
        (2_000_000, 2_400_000, 7, 8)
    );
    let heap = debugger.heap_stats().unwrap();
    assert_eq!((heap.samples, heap.min, heap.max), (10, 200, 400));
    let stack = debugger.stack(true).unwrap();
    assert_eq!(stack.used(), 0x2000);
    assert_eq!(fake.requests(STACK)[0].2, 1);

    debugger.heap_watch(50).unwrap();
    debugger.fault(Fault::SoftwareAbort).unwrap();
    debugger.flush(Some(25)).unwrap();
    debugger.flush(None).unwrap();
    debugger.reset().unwrap();
    assert_eq!(fake.requests(HEAP_WATCH)[0].2, 50);
    assert_eq!(fake.requests(FAULT)[0].2, 2);
    let flushes = fake.requests(FLUSH);
    assert_eq!((flushes[0].2, flushes[0].3), (FLUSH_THEN_RESET, 25));
    assert_eq!((flushes[1].2, flushes[1].3), (0, 0));
    assert_eq!(fake.requests(RESET).len(), 1);
}

#[test]
fn inconsistent_stack_replies_are_refused() {
    assert!(parse_stack(&words(&[0x0900_0000, 0x2_0000, 0x0901_f000, 0x0902_0000])).is_err());
    assert!(parse_stack(&words(&[0x0900_0000, 0x2_0000])).is_err());
}

#[test]
fn site_ids_match_the_core() {
    // From the generated rv_sites.h.
    assert_eq!(site_id("TextView_DrawString_entry"), 0x5258_7f80);
    assert_eq!(site_id("UI_DisplayPreparedLayout_call"), 0xd21f_3e6a);
    assert_eq!(site_id("UI_ApplyInstanceResources_entry"), 0x6a83_19c7);
}

#[test]
fn timings_and_events_parse() {
    let mut b = words(&[2]);
    b.extend(words(&[
        0x5258_7f80,
        124,
        50_583,
        174,
        1279,
        0x7986_a911,
        24,
        417,
        2,
        117,
    ]));
    let timings = parse_timings(&b).unwrap();
    assert_eq!(timings.len(), 2);
    assert_eq!(
        timings[0],
        SiteTiming {
            site: 0x5258_7f80,
            calls: 124,
            total: 50_583,
            min: 174,
            max: 1279
        }
    );
    assert!(parse_timings(&words(&[3, 0, 0, 0, 0, 0])).is_err());

    let mut b = words(&[2, 1]);
    b.extend(words(&[
        100,
        event_kind::FLUSH_BEGIN,
        44,
        200,
        event_kind::FLUSH_END,
        1,
    ]));
    let (events, dropped) = parse_event_log(&b).unwrap();
    assert_eq!(dropped, 1);
    assert_eq!(
        events[1],
        Event {
            time: 200,
            kind: event_kind::FLUSH_END,
            argument: 1
        }
    );
    assert!(parse_event_log(&b[..b.len() - 4]).is_err());
}

#[test]
fn hold_and_site_timing_send_their_arguments() {
    let fake = Fake::new(encode::info(512));
    let mut debugger = fake.debugger();
    debugger.hold(Hold::Unlocked).unwrap();
    let mut timing = vec![0; 24];
    put32(&mut timing, 0, 1);
    put32(&mut timing, 4, 0x5258_7f80);
    fake.reply(TIMINGS, timing);
    assert!(debugger.time_site(Some(0x5258_7f80)).unwrap());
    fake.0.borrow_mut().replies.clear();
    fake.reply(TIMINGS, vec![0; 4]);
    assert!(debugger.time_site(None).unwrap());
    debugger.events(64).unwrap();
    assert_eq!(fake.requests(HOLD)[0].2, 2);
    let sites = fake.requests(TIME_SITE);
    assert_eq!((sites[0].2, sites[0].3), (0x7f80, 0x5258));
    assert_eq!((sites[1].2, sites[1].3), (0, 0));
    assert_eq!(fake.requests(EVENTS)[0].2, 64);
}

#[test]
fn site_timing_waits_for_registration_before_sending_the_next_site() {
    let fake = Fake::new(encode::info(512));
    let mut first = vec![0; 24];
    put32(&mut first, 0, 1);
    put32(&mut first, 4, 17);
    let mut both = first.clone();
    both.resize(44, 0);
    put32(&mut both, 0, 2);
    put32(&mut both, 24, 23);
    for reply in [
        vec![0; 4],
        first.clone(),
        first,
        both.clone(),
        both,
        vec![0; 4],
    ] {
        fake.reply(TIMINGS, reply);
    }
    let mut debugger = fake.debugger();
    assert!(debugger.time_site(Some(17)).unwrap());
    assert!(debugger.time_site(Some(23)).unwrap());
    assert!(debugger.time_site(None).unwrap());
    let requests: Vec<_> = fake
        .0
        .borrow()
        .requests
        .iter()
        .map(|request| request.1)
        .collect();
    assert_eq!(
        requests,
        [TIME_SITE, TIMINGS, TIMINGS, TIME_SITE, TIMINGS, TIMINGS, TIME_SITE, TIMINGS, TIMINGS]
    );
}

#[test]
fn timing_session_stops_after_registration_and_collection_failures() {
    for failed in [2, 3] {
        let fake = Fake::new(encode::info(512));
        let mut debugger = fake.debugger();
        fake.0.borrow_mut().fail_requests = vec![failed];
        if failed == 3 {
            let mut timing = vec![0; 24];
            put32(&mut timing, 0, 1);
            put32(&mut timing, 4, 17);
            fake.reply(TIMINGS, timing);
        }
        fake.reply(TIMINGS, vec![0; 4]);
        let error = debugger.time_sites(&[17], Duration::ZERO).unwrap_err();
        assert_eq!(error.to_string(), "injected read failure");
        assert_eq!(fake.requests(TIME_SITE).last().unwrap().2, 0);
    }
}

#[test]
fn timing_session_only_presses_after_registration_and_cleans_up_on_input_error() {
    for failed in [2, 3] {
        let fake = Fake::new(encode::info(512));
        let mut debugger = fake.debugger();
        fake.0.borrow_mut().fail_requests = vec![failed];
        if failed == 3 {
            let mut timing = vec![0; 24];
            put32(&mut timing, 0, 1);
            put32(&mut timing, 4, 17);
            fake.reply(TIMINGS, timing);
        }
        fake.reply(TIMINGS, vec![0; 4]);
        let error = debugger
            .time_sites_with_press(&[17], Duration::ZERO, Some(Button::Next))
            .unwrap_err();
        assert!(error.to_string().contains("injected"));
        assert_eq!(fake.requests(INPUT).len(), failed - 2);
        assert_eq!(fake.requests(TIME_SITE).last().unwrap().2, 0);
    }
}

#[test]
fn timing_session_reports_both_collection_and_cleanup_errors() {
    let fake = Fake::new(encode::info(512));
    let mut debugger = fake.debugger();
    let mut timing = vec![0; 24];
    put32(&mut timing, 0, 1);
    put32(&mut timing, 4, 17);
    fake.reply(TIMINGS, timing);
    fake.0.borrow_mut().fail_requests = vec![3, 4];
    let error = debugger
        .time_sites(&[17], Duration::ZERO)
        .unwrap_err()
        .to_string();
    assert!(error.contains("injected read failure"), "{error}");
    assert!(
        error.contains("Timing may still be active: injected write failure"),
        "{error}"
    );
}

#[test]
fn timing_session_requires_stop_acknowledgment() {
    let fake = Fake::new(encode::info(512));
    let mut debugger = fake.debugger();
    let mut timing = vec![0; 24];
    put32(&mut timing, 0, 1);
    put32(&mut timing, 4, 17);
    fake.reply(TIMINGS, timing);
    let error = debugger
        .time_sites(&[17], Duration::ZERO)
        .unwrap_err()
        .to_string();
    assert!(
        error.contains("Timing may still be active: stop request timed out"),
        "{error}"
    );
}

#[test]
fn timing_session_returns_results_after_cleanup() {
    let fake = Fake::new(encode::info(512));
    let mut debugger = fake.debugger();
    let mut timing = vec![0; 24];
    put32(&mut timing, 0, 1);
    put32(&mut timing, 4, 17);
    fake.reply(TIMINGS, timing.clone());
    fake.reply(TIMINGS, timing);
    fake.reply(TIMINGS, vec![0; 4]);
    let result = debugger
        .time_sites_with_press(&[17], Duration::ZERO, Some(Button::Next))
        .unwrap();
    let inputs = fake.requests(INPUT);
    assert_eq!(inputs.len(), 2);
    assert_eq!(inputs[0].3, Button::Next as u16);
    assert_eq!(inputs[1].3, 0);
    assert_eq!(result[0].site, 17);
    assert_eq!(fake.requests(TIME_SITE).last().unwrap().2, 0);
}

#[test]
fn a_reset_is_done_when_the_old_connection_fails() {
    let fake = Fake::new(encode::info(512));
    let mut debugger = fake.debugger();
    fake.0.borrow_mut().fail_requests = vec![3];
    debugger
        .wait_gone(Instant::now() + Duration::from_secs(5))
        .unwrap();
    assert_eq!(fake.requests(INFO).len(), 3);
    assert!(debugger.wait_gone(Instant::now()).is_err());
}

#[test]
fn a_mount_is_asked_for_once_and_an_older_extension_is_named() {
    let fake = Fake::new(encode::info(512));
    let mut debugger = fake.debugger();
    debugger.mount_once().unwrap();
    assert_eq!(fake.requests(DISK_MODE)[0].2, DISK_MODE_ONCE);
    fake.0.borrow_mut().stall.push(DISK_MODE);
    let error = debugger.mount_once().unwrap_err().to_string();
    assert!(error.contains("Install Developer Tools"), "{error}");
}

#[test]
fn the_disk_is_back_when_no_mount_is_open() {
    let fake = Fake::new(encode::info(512));
    let mut debugger = fake.debugger();
    // Bits: a computer may mount, one-time mount, the disk is taken, bits 1
    // and 2 are reported.
    for (flags, back) in [
        (0, true),
        (1, true),
        (8, true),
        (9, true),
        (11, false),
        (12, false),
        (13, false),
        (15, false),
    ] {
        put32(&mut fake.0.borrow_mut().info, 56, flags);
        debugger.refresh().unwrap();
        assert_eq!(debugger.disk_back(), back, "{flags}");
    }
}

#[test]
fn disk_mode_waits_until_info_reports_it() {
    let mut info = encode::info(512);
    put32(&mut info, 56, 1);
    let fake = Fake::new(encode::info(512));
    let mut debugger = fake.debugger();
    fake.0.borrow_mut().info = info;
    debugger.set_disk_mode(true).unwrap();
    assert_eq!(fake.requests(DISK_MODE)[0].2, 1);
    assert!(debugger.info().disk_mode);
}

#[test]
fn saved_recordings_match_usb() {
    for words_in in [
        [3, 2, 1, 1, 0, 0, 101, u32::MAX, 1],
        [3, 2, 0, 0, 0, 0, 42, 0, u32::MAX],
        [3, 2, 1, 1, 0, 0, 42, 0, 1],
    ] {
        let fake = Fake::new(encode::info(64));
        fake.reply(RECORDING, words(&words_in));
        let r = fake.debugger().recording().unwrap();
        let data = serde_json::to_vec(&r).unwrap();
        let parsed = super::Recording::from_file(&data).unwrap();
        assert_eq!(parsed.levels.is_some(), words_in[8] != u32::MAX);
        assert_eq!(parsed.underruns.is_some(), words_in[7] != u32::MAX);
        assert_eq!(serde_json::to_vec(&parsed).unwrap(), data);
    }
    assert!(super::Recording::from_file(
        br#"{"state":"complete","samples":2,"levels":[1,2,0,0],"boosted":1}"#
    )
    .is_err());
}

#[test]
fn usb_timeline_pages_match_disk_and_reject_mixed_recordings() {
    let json=br#"{"state":"complete","samples":1,"levels":[1,0,0,0],"boosted":1,"minimum_percent":6,"underruns":5,"context":{"interval_ms":500},"timeline":[{"time_ms":500,"screen":"example/list","game":"Example","game_callback_us":1200,"game_section":"physics","game_units":19,"vm_function":2,"vm_offset":7,"vm_native":-1,"layout_id":1,"layout_changes":1,"wheel_motion":true,"buttons":["menu"],"fps":20,"frames":10,"slow_frames":1,"max_frame_us":42000,"peak_at_ms":450,"peak_screen":"Music","peak_layout_id":1,"cpu_percent":90,"mhz":216,"boost":true,"music_active":true,"sample_rate":44100,"underruns":5,"buffer_percent":6}]}"#;
    for different in [false, true] {
        let mut info = encode::info(4096);
        info[56] |= 16;
        let fake = Fake::new(info);
        fake.reply(RECORDING, words(&[3, 1, 1, 0, 0, 0, 6, 5, 1]));
        for (i, chunk) in [&json[..120], &json[120..]].into_iter().enumerate() {
            let mut b = words(&[
                if different { i as u32 } else { 0 },
                chunk.len() as u32,
                i as u32,
            ]);
            b.extend_from_slice(chunk);
            b.extend_from_slice(&[0; 4]);
            fake.reply(RECORDING, b);
        }
        let r = fake.debugger().recording();
        if different {
            assert!(r.is_err());
        } else {
            assert_eq!(
                serde_json::to_value(r.unwrap()).unwrap(),
                serde_json::from_slice::<serde_json::Value>(json).unwrap()
            );
        }
    }
}

#[test]
fn recording_resolves_only_known_layouts_for_its_firmware() {
    assert!(LAYOUTS.windows(2).all(|pair| pair[0].0 < pair[1].0));
    let name = "RES_CoverFlow_Screen_Default";
    let id = LAYOUTS.iter().find(|(_, n)| *n == name).unwrap().0;
    let firmware = &crate::firmware::current().inputs["osos.bin"].sha256[..8];
    let mut source = serde_json::json!({"state":"complete","samples":1,"underruns":0,
        "context":{"firmware_id":firmware},
        "timeline":[{"time_ms":0,"layout_id":id,"layout_changes":0,"wheel_motion":false,
          "buttons":[],"underruns":0,"peak_layout_id":0,"peak_screen":"Other"}]});
    for expected in [Some(name), None] {
        let r = Recording::from_file(&serde_json::to_vec(&source).unwrap()).unwrap();
        assert_eq!(r.timeline[0].screen.as_deref(), expected);
        assert!(r.timeline[0].peak_screen.is_none());
        assert_eq!(r.timeline[0].layout_id, id);
        source["context"]["firmware_id"] = "different".into();
    }
}
