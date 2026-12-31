// SPDX-License-Identifier: GPL-3.0-only
use super::{protocol::*, symbols::*, Debugger};
use crate::{invalid, Result};
use serde::Serialize;
use std::{
    thread::sleep,
    time::{Duration, Instant},
};

#[derive(Debug, Serialize)]
pub struct Metrics {
    pub time_us: u32,
    pub fps: u32,
    pub max_us: u32,
    pub cpu_percent: u32,
    pub mhz: u32,
    pub free: u32,
    pub largest_block: u32,
    pub extensions: u32,
    pub audio_bytes: u32,
    pub capacity: u32,
    pub audio_percent: Option<u32>,
    pub sample_rate: u32,
    pub buffered_ms: Option<u64>,
    pub underruns: u32,
    pub requests: u32,
    pub boost: u32,
    pub governor: u32,
}

#[derive(Debug, Serialize, serde::Deserialize)]
pub struct Recording {
    pub state: String,
    pub samples: u32,
    pub levels: Option<[u32; 4]>,
    pub minimum_percent: Option<u32>,
    pub underruns: Option<u32>,
    pub boosted: Option<u32>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub context: Option<serde_json::Value>,
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub timeline: Vec<RecordingInterval>,
}

#[derive(Debug, Serialize, serde::Deserialize)]
pub struct RecordingInterval {
    pub time_ms: u32,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub screen: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub game: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub game_callback_us: Option<u32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub game_section: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub game_units: Option<u32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub vm_function: Option<u32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub vm_offset: Option<u32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub vm_native: Option<i32>,
    pub layout_id: u32,
    pub layout_changes: u32,
    pub wheel_motion: bool,
    pub buttons: Vec<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub fps: Option<u32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub frames: Option<u32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub slow_frames: Option<u32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub max_frame_us: Option<u32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub peak_at_ms: Option<u32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub peak_screen: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub peak_layout_id: Option<u32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub cpu_percent: Option<u32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub mhz: Option<u32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub boost: Option<bool>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub music_active: Option<bool>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub sample_rate: Option<u32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub underruns: Option<u32>,
    pub buffer_percent: Option<u32>,
}

fn resolve_screen(name: &mut Option<String>, id: u32, matching_firmware: bool) {
    if matching_firmware {
        if let Ok(index) = LAYOUTS.binary_search_by_key(&id, |(key, _)| *key) {
            *name = Some(LAYOUTS[index].1.to_owned());
            return;
        }
    }
    // Older reports called every unrecognised layout "Other".
    if name.as_deref() == Some("Other") {
        *name = None;
    }
}

impl Recording {
    pub const MAX_BYTES: usize = 512 * 1024;

    pub fn from_file(bytes: &[u8]) -> Result<Self> {
        let mut r: Self =
            serde_json::from_slice(bytes).map_err(|_| invalid("Invalid recording JSON"))?;
        if r.state != "complete"
            || r.samples == 0
            || (r.levels.is_none() && r.underruns.is_none())
            || r.levels.is_some() != r.boosted.is_some()
            || r.boosted.is_some_and(|n| n > r.samples)
            || r.levels.is_some_and(|counts| {
                counts.into_iter().map(u64::from).sum::<u64>() != u64::from(r.samples)
            })
            || r.minimum_percent
                .is_some_and(|n| n > 100 || r.underruns.is_none())
        {
            return Err(invalid("Invalid recording summary"));
        }
        if r.context.is_none() && r.timeline.is_empty() {
            return Ok(r);
        }
        if !r.context.as_ref().is_some_and(serde_json::Value::is_object)
            || r.timeline.len() != r.samples as usize
            || r.timeline.windows(2).any(|w| w[0].time_ms > w[1].time_ms)
            || r.timeline.iter().any(|t| {
                t.buffer_percent.is_some_and(|v| v > 100)
                    || t.peak_at_ms.is_some_and(|v| v > t.time_ms)
                    || t.slow_frames > t.frames
                    || t.fps.is_some() != r.levels.is_some()
                    || t.underruns.is_some() != r.underruns.is_some()
            })
        {
            return Err(invalid("Invalid recording timeline"));
        }
        // A runtime layout ID can change between boots. Never infer a name
        // from the preceding screen or from another firmware's resource table.
        let firmware = &crate::firmware::current().inputs["osos.bin"].sha256[..8];
        let matches = r
            .context
            .as_ref()
            .and_then(|c| c["firmware_id"].as_str())
            .is_some_and(|id| id.eq_ignore_ascii_case(firmware));
        for row in &mut r.timeline {
            resolve_screen(&mut row.screen, row.layout_id, matches);
            if let Some(id) = row.peak_layout_id {
                resolve_screen(&mut row.peak_screen, id, matches);
            }
        }
        Ok(r)
    }
}

#[derive(Debug, Serialize)]
pub struct Task {
    pub id: usize,
    pub name: String,
    pub priority: u32,
    pub status: u32,
    pub states: Vec<&'static str>,
    pub saved_sp: Option<u32>,
    pub stack: u32,
    pub stack_bytes: u32,
}

#[derive(Debug, Serialize)]
pub struct Resource {
    pub name: &'static str,
    pub owner: Option<usize>,
    pub first_waiter: Option<usize>,
    pub locks: u32,
    pub conflicts: u32,
}

#[derive(Debug, Serialize)]
pub struct Diagnostics {
    pub tasks: Vec<Task>,
    pub resources: Vec<Resource>,
}

fn field(data: &[u8], at: usize) -> u32 {
    u32::from_le_bytes(data[at..at + 4].try_into().unwrap())
}

fn states(status: usize) -> Vec<&'static str> {
    if status == 0 {
        return vec!["ready"];
    }
    [
        (KERNEL_TASK_STATUS_SUSPENDED, "suspended"),
        (KERNEL_TASK_STATUS_DELAYED, "delayed"),
        (KERNEL_TASK_STATUS_BLOCKED, "blocked"),
        (KERNEL_TASK_STATUS_WAIT_MESSAGE, "message"),
        (KERNEL_TASK_STATUS_WAIT_RESOURCE, "resource"),
        (KERNEL_TASK_STATUS_WAIT_QUEUE, "queue"),
        (KERNEL_TASK_STATUS_WAIT_SEMAPHORE, "semaphore"),
    ]
    .into_iter()
    .filter_map(|(bit, name)| (status & bit != 0).then_some(name))
    .collect()
}

impl Debugger {
    pub fn metrics(&mut self) -> Result<Metrics> {
        let deadline = Instant::now() + Duration::from_secs(3);
        loop {
            let [time_us, fps, max_us, cpu_percent, mhz, free, largest_block, extensions, audio_bytes, capacity, underruns, requests, boost, governor, sample_rate] =
                words(&self.read_reply(METRICS, 0, 60)?, "METRICS")?;
            if time_us != 0 {
                if audio_bytes > capacity {
                    return Err(invalid("Invalid audio queue length"));
                }
                let audio_percent = (u64::from(audio_bytes) * 100)
                    .checked_div(u64::from(capacity))
                    .map(|n| n as u32);
                return Ok(Metrics {
                    time_us,
                    fps,
                    max_us,
                    cpu_percent,
                    mhz,
                    free,
                    largest_block,
                    extensions,
                    audio_bytes,
                    capacity,
                    audio_percent,
                    sample_rate,
                    // Output queue frames are 16-bit stereo.
                    buffered_ms: (u64::from(audio_bytes) * 250).checked_div(u64::from(sample_rate)),
                    underruns,
                    requests,
                    boost,
                    governor,
                });
            }
            if Instant::now() >= deadline {
                return Err(invalid("No metrics from UI task. Try debug diagnose"));
            }
            sleep(Duration::from_millis(150));
        }
    }

    pub fn recording(&mut self) -> Result<Recording> {
        let [state, samples, a, b, c, d, minimum, underruns, boosted] =
            words(&self.read_reply(RECORDING, 0, 36)?, "RECORDING")?;
        let state = *["idle", "waiting", "recording", "complete"]
            .get(state as usize)
            .ok_or_else(|| invalid("Invalid recording state"))?;
        if state == "complete" && self.info.recording_timeline {
            let mut json = Vec::new();
            let mut generation = None;
            // 640 samples at four rows per page.
            for page in 1..=160 {
                let b = self.read_reply(RECORDING, page, 4096)?;
                if b.len() < 12 {
                    return Err(invalid("Short recording page"));
                }
                let [id, n, last] = words(&b[..12], "recording page")?;
                if generation.replace(id).is_some_and(|old| old != id) {
                    return Err(invalid("Recording changed during transfer"));
                }
                if n == 0 || n as usize > b.len() - 12 || last > 1 {
                    return Err(invalid("Invalid recording page"));
                }
                if json.len() + n as usize > Recording::MAX_BYTES {
                    return Err(invalid("Recording too large"));
                }
                json.extend_from_slice(&b[12..12 + n as usize]);
                if last == 1 {
                    let r = Recording::from_file(&json)?;
                    if r.samples != samples || r.timeline.is_empty() {
                        return Err(invalid("Incomplete recording transfer"));
                    }
                    return Ok(r);
                }
            }
            return Err(invalid("Recording too large"));
        }
        Ok(Recording {
            context: None,
            timeline: Vec::new(),
            state: state.into(),
            samples,
            levels: (boosted != u32::MAX).then_some([a, b, c, d]),
            minimum_percent: (samples != 0 && minimum <= 100).then_some(minimum),
            underruns: (underruns != u32::MAX).then_some(underruns),
            boosted: (boosted != u32::MAX).then_some(boosted),
        })
    }

    pub fn underruns(&mut self) -> Result<u32> {
        self.require_firmware()?;
        self.read_u32(ADDR_AUDIO_OUTPUT_QUEUE + AUDIO_OUTPUT_QUEUE_UNDERRUNS as u32)
    }

    /// READ only. A stalled UI task cannot service timers.
    pub fn diagnose(&mut self) -> Result<Diagnostics> {
        self.require_firmware()?;
        let highest = self.read_u32(ADDR_KERNEL_TASK_COUNT)? as usize;
        if highest > 1024 {
            return Err(invalid("Invalid kernel task count"));
        }
        let table = self.read(ADDR_KERNEL_TASKS, (highest + 1) * KERNEL_TASK_BYTES)?;
        let id_of = |address: u32| {
            let offset = address.checked_sub(ADDR_KERNEL_TASKS)? as usize;
            (offset < table.len() && offset.is_multiple_of(KERNEL_TASK_BYTES))
                .then_some(offset / KERNEL_TASK_BYTES)
        };
        let current = id_of(self.read_u32(ADDR_KERNEL_CURRENT_TASK)?);
        let mut tasks = Vec::new();
        for (id, t) in table.as_chunks::<KERNEL_TASK_BYTES>().0.iter().enumerate() {
            let stack = field(t, KERNEL_TASK_STACK);
            let stack_bytes = field(t, KERNEL_TASK_STACK_BYTES);
            let status = field(t, KERNEL_TASK_STATUS);
            if stack == 0 || stack_bytes == 0 || status as usize & KERNEL_TASK_STATUS_INACTIVE != 0
            {
                continue;
            }
            let thread = field(t, KERNEL_TASK_THREAD);
            let name = (thread != 0)
                .then(|| thread.checked_add(THREAD_RECORD_NAME as u32))
                .flatten()
                .and_then(|at| {
                    self.read(at, THREAD_RECORD_STACK_BASE - THREAD_RECORD_NAME)
                        .ok()
                })
                .map(|b| {
                    String::from_utf8_lossy(b.split(|&v| v == 0).next().unwrap_or_default())
                        .escape_default()
                        .to_string()
                })
                .unwrap_or_default();
            let sp = field(t, KERNEL_TASK_CONTEXT);
            let saved_sp = (Some(id) != current
                && (stack..stack.saturating_add(stack_bytes)).contains(&sp))
            .then_some(sp);
            tasks.push(Task {
                id,
                name,
                priority: field(t, KERNEL_TASK_PRIORITY),
                status,
                states: states(status as usize),
                saved_sp,
                stack,
                stack_bytes,
            });
        }
        let mut locks = vec![
            ("CPU clock", KERNEL_RESOURCE_CPU_SPEED),
            ("PMU", KERNEL_RESOURCE_PMU),
            ("I2C0", KERNEL_RESOURCE_I2C0),
            ("FAT", self.read_u32(ADDR_FAT_LOCK_RESOURCE)? as usize),
        ];
        for (name, addr) in [
            ("Audio decode", ADDR_AUDIO_DECODE_LOCK),
            ("Audio pending", ADDR_AUDIO_DECODE_PENDING_LOCK),
        ] {
            let handle = self.read_u32(addr)?;
            if handle != 0 {
                locks.push((name, self.read_u32(handle)? as usize));
            }
        }
        let mut resources = Vec::new();
        for (name, id) in locks {
            if id == 0 {
                continue;
            }
            let addr = id
                .checked_mul(KERNEL_RESOURCE_BYTES)
                .and_then(|v| u32::try_from(v).ok())
                .and_then(|v| ADDR_KERNEL_RESOURCES.checked_add(v))
                .ok_or_else(|| invalid("Invalid resource number"))?;
            let r = self.read(addr, KERNEL_RESOURCE_BYTES)?;
            resources.push(Resource {
                name,
                owner: id_of(field(&r, KERNEL_RESOURCE_OWNER)),
                first_waiter: id_of(field(&r, KERNEL_RESOURCE_WAITERS)),
                locks: field(&r, KERNEL_RESOURCE_LOCKS),
                conflicts: field(&r, KERNEL_RESOURCE_CONFLICTS),
            });
        }
        Ok(Diagnostics { tasks, resources })
    }
}
