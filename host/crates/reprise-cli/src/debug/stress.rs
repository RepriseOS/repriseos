// SPDX-License-Identifier: GPL-3.0-only
//! Repeat a feature test. The script is data, never a shell command.
use super::{read_bounded, Button, CliResult, Debugger, Screen};
use reprise_device::Metrics;
use serde::Serialize;
use std::{
    path::PathBuf,
    thread::sleep,
    time::{Duration, Instant},
};

#[derive(Debug, PartialEq, Eq)]
pub(super) enum Plan {
    Path(String),
    Script(PathBuf),
}

#[derive(Debug)]
enum Step {
    Goto(String),
    Focus(String),
    Press(Button),
    Scroll(i32),
    Wait(Duration),
    Expect(Check),
    Metrics(String),
}

#[derive(Debug)]
enum Check {
    Title(String),
    Text(String),
    Value(String, String),
}

impl Check {
    fn matches(&self, s: &Screen) -> bool {
        match self {
            Self::Title(title) => s.title == *title,
            Self::Text(text) => {
                s.text.contains(text) || s.preview.contains(text) || s.row(text).is_some()
            }
            Self::Value(label, value) => {
                s.row(label).and_then(|row| row.value.as_ref()) == Some(value)
            }
        }
    }
}

fn parse(line: &str) -> Result<Step, String> {
    let (cmd, arg) = line
        .split_once(char::is_whitespace)
        .ok_or("Expected a command and argument")?;
    let arg = arg.trim();
    match cmd {
        "goto" => Ok(Step::Goto(arg.into())),
        "focus" => Ok(Step::Focus(arg.into())),
        "press" => Ok(Step::Press(arg.parse()?)),
        "scroll" => Ok(Step::Scroll(
            arg.parse().map_err(|_| "Expected signed scroll steps")?,
        )),
        "wait" => Ok(Step::Wait(Duration::from_millis(
            arg.parse().map_err(|_| "Expected milliseconds")?,
        ))),
        "metrics" => Ok(Step::Metrics(arg.into())),
        "expect-title" => Ok(Step::Expect(Check::Title(arg.into()))),
        "expect-text" => Ok(Step::Expect(Check::Text(arg.into()))),
        "expect-value" => {
            let (label, value) = arg.split_once('=').ok_or("Expected LABEL = VALUE")?;
            if label.trim().is_empty() || value.trim().is_empty() {
                return Err("Expected LABEL = VALUE".into());
            }
            Ok(Step::Expect(Check::Value(
                label.trim().into(),
                value.trim().into(),
            )))
        }
        _ => Err(format!("Unknown stress step {cmd}")),
    }
}

pub(super) struct Script(Vec<(usize, Step)>);

#[derive(Serialize)]
pub(super) struct Checkpoint {
    pub name: String,
    pub metrics: Metrics,
}

impl Plan {
    pub fn load(&self) -> CliResult<Script> {
        match self {
            Self::Path(path) => Ok(Script(vec![(1, Step::Goto(path.clone()))])),
            Self::Script(path) => {
                Script::compile(&String::from_utf8(read_bounded(path, 64 * 1024)?)?)
            }
        }
    }
}

impl Script {
    fn compile(text: &str) -> CliResult<Self> {
        let mut steps = Vec::new();
        for (i, line) in text.lines().enumerate() {
            let line = line.trim();
            if line.is_empty() || line.starts_with('#') {
                continue;
            }
            let step = parse(line).map_err(|e| format!("Line {}: {e}", i + 1))?;
            steps.push((i + 1, step));
        }
        if steps.is_empty() {
            return Err("Empty stress script".into());
        }
        Ok(Self(steps))
    }

    pub fn run(&self, d: &mut Debugger) -> CliResult<(Screen, Vec<Checkpoint>)> {
        let mut checks = Vec::new();
        for (line, step) in &self.0 {
            step.run(d, &mut checks)
                .map_err(|e| format!("line {line} {step:?}: {e}"))?;
        }
        Ok((d.screen()?, checks))
    }
}

impl Step {
    fn run(&self, d: &mut Debugger, checks: &mut Vec<Checkpoint>) -> CliResult<()> {
        match self {
            Self::Goto(path) => {
                d.goto(path)?;
            }
            Self::Focus(label) => {
                d.focus(label)?;
            }
            // A second press could undo a toggle or invoke a different action.
            Self::Press(button) => d.press(*button)?,
            Self::Scroll(n) => d.scroll(*n)?,
            Self::Wait(duration) => sleep(*duration),
            Self::Metrics(name) => checks.push(Checkpoint {
                name: name.clone(),
                metrics: d.metrics()?,
            }),
            Self::Expect(check) => {
                let until = Instant::now() + Duration::from_secs(3);
                loop {
                    let s = d.screen()?;
                    if check.matches(&s) {
                        break;
                    }
                    if Instant::now() >= until {
                        return Err(format!(
                            "Check failed on {:?}, rows {:?}, text {:?}",
                            s.title, s.rows, s.text
                        )
                        .into());
                    }
                    sleep(Duration::from_millis(100));
                }
            }
        }
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use reprise_device::Row;
    #[test]
    fn checks_include_canvas_and_setting_values() {
        let screen = Screen {
            title: "Overlay".into(),
            rows: vec![Row {
                label: "Frame Time".into(),
                value: Some("On".into()),
                ..Default::default()
            }],
            text: vec!["Boost".into()],
            ..Default::default()
        };
        for (line, ok) in [
            ("expect-value Frame Time = On", true),
            ("expect-value Frame Time = Off", false),
            ("expect-title Overlay", true),
            ("expect-text Boost", true),
            ("expect-text Missing", false),
        ] {
            let Step::Expect(check) = parse(line).unwrap() else {
                panic!()
            };
            assert_eq!(check.matches(&screen), ok);
        }
    }
    #[test]
    fn validate_all_steps_before_using_usb() {
        let script =
            Script::compile(include_str!("../../../../examples/frame-time.steps")).unwrap();
        assert_eq!(
            script
                .0
                .iter()
                .filter(|(_, step)| matches!(step, Step::Press(_)))
                .count(),
            2
        );
        for bad in [
            "# empty",
            "press select\ninvalid command",
            "wait -1",
            "expect-value Timer =",
            "scroll down",
        ] {
            assert!(Script::compile(bad).is_err());
        }
    }
}
