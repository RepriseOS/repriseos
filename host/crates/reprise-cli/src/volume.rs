// SPDX-License-Identifier: GPL-3.0-only
//! The iPod's volume on this computer: find it, copy firmware, extensions and
//! themes to it, eject it.

use super::{read_bounded, CliResult};
use std::{
    fs::{self, File},
    io::{self, Read, Seek, SeekFrom, Write},
    path::{Path, PathBuf},
    process::Command,
    thread::sleep,
    time::{Duration, Instant},
};

/// How long the computer gets to mount the iPod.
const MOUNT_TIMEOUT: Duration = Duration::from_secs(40);
/// Linux without automount: when this tool mounts the iPod itself.
const AUTOMOUNT_TIME: Duration = Duration::from_secs(6);
const MOUNT_RETRY: Duration = Duration::from_secs(3);
const EJECT_TRIES: usize = 3;
const MAX_FILE: usize = 64 << 20;

const FIRMWARE: &str = "Reprise/Firmware";
const EXTENSIONS: &str = "Reprise/Extensions";
const THEMES: &str = "Reprise/Themes";
const LOADER: &str = "loader.bin";

/// loader.bin: its size, and where it holds the serial number and the
/// firmware id of the iPod it was built for.
const LOADER_BYTES: usize = 0x2b800;
const LOADER_IDENTITY: [std::ops::Range<usize>; 2] = [0x25118..0x25128, 0x25138..0x25140];

pub(super) fn supported() -> CliResult<()> {
    if cfg!(any(target_os = "macos", target_os = "linux")) {
        Ok(())
    } else {
        Err(
            "mount, unmount and install run on macOS and Linux. Use disk-mode on and off here."
                .into(),
        )
    }
}

/// A file to install, read and checked.
#[derive(Debug)]
pub(super) struct Item {
    folder: &'static str,
    name: String,
    bytes: Vec<u8>,
}

impl Item {
    pub(super) fn path(&self) -> String {
        format!("/{}/{}", self.folder, self.name)
    }

    /// The core and extensions load at the start. Themes load after disk mode.
    pub(super) fn needs_restart(&self) -> bool {
        self.folder != THEMES
    }
}

fn destination(name: &str) -> Option<(&'static str, &'static [u8])> {
    match name {
        "reprise.bin" => return Some((FIRMWARE, b"87021.0")),
        LOADER => return Some((FIRMWARE, b"")),
        _ => {}
    }
    let (stem, extension) = name.rsplit_once('.')?;
    match extension {
        _ if stem.is_empty() || stem.starts_with('.') => None,
        "rvx" => Some((EXTENSIONS, b"RVX0")),
        "rvt" => Some((THEMES, b"RVT0")),
        _ => None,
    }
}

pub(super) fn read_items(paths: &[String]) -> CliResult<Vec<Item>> {
    let mut items: Vec<Item> = Vec::new();
    for path in paths {
        let name = Path::new(path)
            .file_name()
            .and_then(|name| name.to_str())
            .unwrap_or_default();
        let (folder, magic) = destination(name).ok_or_else(|| {
            format!("{path}: install takes reprise.bin, loader.bin, .rvx and .rvt files")
        })?;
        let bytes = read_bounded(path, MAX_FILE).map_err(|e| format!("{path}: {e}"))?;
        if bytes.is_empty() || !bytes.starts_with(magic) {
            return Err(format!("{path}: the content does not match the file name").into());
        }
        if name == LOADER && bytes.len() != LOADER_BYTES {
            return Err(format!("{path}: expected {LOADER_BYTES} bytes").into());
        }
        if items
            .iter()
            .any(|item| item.name.eq_ignore_ascii_case(name))
        {
            return Err(format!("{name} is given twice").into());
        }
        items.push(Item {
            folder,
            name: name.into(),
            bytes,
        });
    }
    Ok(items)
}

fn is_ipod(root: &Path) -> bool {
    root.join(FIRMWARE).is_dir() && root.join("iPod_Control").is_dir()
}

/// Mount points in /proc/self/mounts with their devices. Spaces and other
/// special characters are octal escapes there.
#[cfg(any(target_os = "linux", test))]
fn parse_mounts(text: &str) -> Vec<(String, PathBuf)> {
    let unescape = |field: &str| {
        let (mut out, mut rest) = (Vec::new(), field.as_bytes());
        while let Some((&byte, tail)) = rest.split_first() {
            let code = (byte == b'\\')
                .then(|| tail.get(..3))
                .flatten()
                .and_then(|digits| std::str::from_utf8(digits).ok())
                .and_then(|digits| u8::from_str_radix(digits, 8).ok());
            match code {
                Some(code) => {
                    out.push(code);
                    rest = &tail[3..];
                }
                None => {
                    out.push(byte);
                    rest = tail;
                }
            }
        }
        String::from_utf8_lossy(&out).into_owned()
    };
    text.lines()
        .filter_map(|line| {
            let mut fields = line.split(' ');
            let device = fields.next().filter(|device| device.starts_with("/dev/"))?;
            Some((unescape(device), unescape(fields.next()?).into()))
        })
        .collect()
}

#[cfg(target_os = "linux")]
fn mount_points() -> CliResult<Vec<PathBuf>> {
    Ok(parse_mounts(&fs::read_to_string("/proc/self/mounts")?)
        .into_iter()
        .map(|(_, path)| path)
        .collect())
}

#[cfg(not(target_os = "linux"))]
fn mount_points() -> CliResult<Vec<PathBuf>> {
    Ok(match fs::read_dir("/Volumes") {
        Ok(entries) => entries.filter_map(|e| Some(e.ok()?.path())).collect(),
        Err(_) => Vec::new(),
    })
}

fn only(mut found: Vec<PathBuf>) -> CliResult<Option<PathBuf>> {
    match found.len() {
        0 | 1 => Ok(found.pop()),
        _ => Err(format!(
            "Several iPods are mounted. Choose one with --volume: {}",
            found
                .iter()
                .map(|path| path.display().to_string())
                .collect::<Vec<_>>()
                .join(", ")
        )
        .into()),
    }
}

/// The mounted iPod with RepriseOS, or the one at `chosen`.
pub(super) fn find(chosen: Option<&str>) -> CliResult<Option<PathBuf>> {
    if let Some(chosen) = chosen {
        let path = PathBuf::from(chosen);
        return Ok(is_ipod(&path).then_some(path));
    }
    only(mount_points()?.into_iter().filter(|p| is_ipod(p)).collect())
}

/// Ask udisks to mount every volume of an attached iPod. Errors show up as a
/// volume that stays away.
#[cfg(target_os = "linux")]
fn mount_by_hand() {
    for device in ipod_devices() {
        let _ = Command::new("udisksctl")
            .args(["mount", "--no-user-interaction", "-b"])
            .arg(device)
            .output();
    }
}

/// The system mounts every volume it can read.
#[cfg(not(target_os = "linux"))]
fn mount_by_hand() {}

pub(super) fn wait(chosen: Option<&str>) -> CliResult<PathBuf> {
    let start = Instant::now();
    let mut by_hand = AUTOMOUNT_TIME;
    loop {
        if let Some(path) = find(chosen)? {
            return Ok(path);
        }
        if start.elapsed() > MOUNT_TIMEOUT {
            return Err(format!(
                "The computer did not mount the iPod within {} s. Reconnect the cable and try again.",
                MOUNT_TIMEOUT.as_secs()
            )
            .into());
        }
        if start.elapsed() > by_hand {
            mount_by_hand();
            by_hand = start.elapsed() + MOUNT_RETRY;
        }
        sleep(Duration::from_millis(250));
    }
}

fn tool(command: &mut Command) -> Result<(), String> {
    let name = command.get_program().to_string_lossy().into_owned();
    let output = command.output().map_err(|e| format!("{name}: {e}"))?;
    if output.status.success() {
        return Ok(());
    }
    let text = [output.stdout, output.stderr].concat();
    Err(format!("{name}: {}", String::from_utf8_lossy(&text).trim()))
}

/// The D-Bus path of a device's drive in the output of `udisksctl info`.
#[cfg(any(target_os = "linux", test))]
fn parse_drive(text: &str) -> Option<&str> {
    let value = text.lines().find_map(|l| l.trim().strip_prefix("Drive:"))?;
    let path = value.trim().trim_matches('\'');
    path.starts_with("/org/freedesktop/UDisks2/drives/")
        .then_some(path)
}

/// udisks ejects for the user at the computer. `eject` needs root there.
#[cfg(target_os = "linux")]
fn eject_device(device: &Path) -> Result<(), String> {
    let output = Command::new("udisksctl")
        .env("LC_ALL", "C")
        .args(["info", "-b"])
        .arg(device)
        .output()
        .map_err(|e| format!("udisksctl: {e}"))?;
    let text = String::from_utf8_lossy(&output.stdout);
    let drive = parse_drive(&text)
        .ok_or_else(|| format!("udisks has no drive for {}", device.display()))?;
    let mut tries = 1;
    loop {
        match tool(Command::new("busctl").args([
            "--system",
            "call",
            "org.freedesktop.UDisks2",
            drive,
            "org.freedesktop.UDisks2.Drive",
            "Eject",
            "a{sv}",
            "0",
        ])) {
            Err(_) if tries < EJECT_TRIES => {
                tries += 1;
                sleep(Duration::from_secs(1));
            }
            result => return result,
        }
    }
}

/// The partitions and the disk of every attached iPod.
#[cfg(target_os = "linux")]
fn ipod_devices() -> Vec<PathBuf> {
    fs::read_dir("/dev/disk/by-id")
        .into_iter()
        .flatten()
        .flatten()
        .filter(|e| {
            e.file_name()
                .to_string_lossy()
                .starts_with("usb-Apple_iPod")
        })
        .map(|e| e.path())
        .collect()
}

/// Eject an attached iPod that is not mounted. False when there is none.
#[cfg(target_os = "linux")]
pub(super) fn eject_unmounted() -> CliResult<bool> {
    match ipod_devices().first() {
        Some(device) => Ok(eject_device(device).map(|()| true)?),
        None => Ok(false),
    }
}

/// `diskutil eject` leaves no such iPod behind.
#[cfg(not(target_os = "linux"))]
pub(super) fn eject_unmounted() -> CliResult<bool> {
    Ok(false)
}

/// The unmount hides the device from a second call, so the eject has its own
/// tries.
#[cfg(target_os = "linux")]
fn eject_once(volume: &Path) -> Result<(), String> {
    let mounts = fs::read_to_string("/proc/self/mounts").map_err(|e| e.to_string())?;
    let volume = fs::canonicalize(volume).map_err(|e| e.to_string())?;
    let (device, _) = parse_mounts(&mounts)
        .into_iter()
        .find(|(_, path)| *path == volume)
        .ok_or_else(|| format!("{} is no mount point", volume.display()))?;
    tool(Command::new("udisksctl").args(["unmount", "--no-user-interaction", "-b", &device]))?;
    eject_device(Path::new(&device))
}

#[cfg(not(target_os = "linux"))]
fn eject_once(volume: &Path) -> Result<(), String> {
    tool(Command::new("diskutil").arg("eject").arg(volume))
}

/// A volume in use fails after a few tries.
pub(super) fn eject(volume: &Path) -> CliResult<()> {
    let mut tries = 1;
    loop {
        match eject_once(volume) {
            Ok(()) => return Ok(()),
            Err(_) if tries < EJECT_TRIES && is_ipod(volume) => {
                tries += 1;
                sleep(Duration::from_secs(2));
            }
            Err(e) => return Err(format!("The eject failed. {e}").into()),
        }
    }
}

const REBOOT_REQUEST: &str = "iPod_Control/Device/RepriseReboot1.req";

/// Check the installed core before replacing it. The installer uses the same
/// path in the resident payload to recognize reboot-on-eject support.
pub(super) fn supports_eject_restart(volume: &Path) -> bool {
    fn check(mut file: File) -> io::Result<bool> {
        const PATH: &[u8] = b"iPod_Control\\Device\\RepriseReboot1.req\0";
        // Only read the tail containing the payload over USB.
        let start = file.metadata()?.len().saturating_sub(1 << 20);
        file.seek(SeekFrom::Start(start))?;
        let mut bytes = Vec::new();
        file.take(1 << 20).read_to_end(&mut bytes)?;
        Ok(bytes.windows(PATH.len()).any(|part| part == PATH))
    }
    File::open(volume.join(FIRMWARE).join("reprise.bin"))
        .and_then(check)
        .unwrap_or(false)
}

/// Arm the restart only after every install write succeeded. Never overwrite
/// an existing file or leave our request on a still-mounted failed eject.
fn request_restart(volume: &Path, eject: impl FnOnce(&Path) -> CliResult<()>) -> CliResult<()> {
    let path = volume.join(REBOOT_REQUEST);
    let mut file = File::create_new(&path)?;
    let written = file.write_all(b"RBR1").and_then(|_| file.sync_all());
    drop(file);
    if let Err(error) = written {
        let _ = fs::remove_file(path);
        return Err(error.into());
    }
    if let Err(error) = eject(volume) {
        if is_ipod(volume) && read_bounded(&path, 4).is_ok_and(|bytes| bytes == b"RBR1") {
            fs::remove_file(path)
                .map_err(|e| format!("{error}. Could not cancel the restart request: {e}"))?;
        }
        return Err(error);
    }
    Ok(())
}

pub(super) fn eject_and_restart(volume: &Path) -> CliResult<()> {
    request_restart(volume, eject)
}

/// loader.bin starts only the iPod it was built for.
fn check_loader(volume: &Path, bytes: &[u8]) -> CliResult<()> {
    let installed = read_bounded(volume.join(FIRMWARE).join(LOADER), MAX_FILE)
        .map_err(|e| format!("Cannot compare loader.bin with the one on the iPod: {e}"))?;
    if installed.len() != LOADER_BYTES
        || LOADER_IDENTITY
            .into_iter()
            .any(|range| installed[range.clone()] != bytes[range])
    {
        return Err("This loader.bin was built for another iPod".into());
    }
    Ok(())
}

/// Reads past the computer's cache where the system allows it.
fn read_back(path: &Path) -> io::Result<Vec<u8>> {
    let mut file = File::open(path)?;
    #[cfg(target_os = "macos")]
    {
        use std::os::fd::AsRawFd;
        // SAFETY: a valid descriptor and an integer argument.
        unsafe { libc::fcntl(file.as_raw_fd(), libc::F_NOCACHE, 1) };
    }
    let mut bytes = Vec::new();
    file.read_to_end(&mut bytes)?;
    Ok(bytes)
}

fn write_checked(path: &Path, bytes: &[u8]) -> CliResult<()> {
    let mut file = File::create(path)?;
    file.write_all(bytes)?;
    file.sync_all()?;
    drop(file);
    if read_back(path)? != bytes {
        return Err("the copy on the iPod differs".into());
    }
    Ok(())
}

/// Copy every file under a temporary name and compare it, then put all of
/// them in place. A failed copy leaves the installed files as they were.
pub(super) fn install(volume: &Path, items: &[Item]) -> CliResult<()> {
    for item in items.iter().filter(|item| item.name == LOADER) {
        check_loader(volume, &item.bytes)?;
    }
    let temporary = |item: &Item| {
        volume
            .join(item.folder)
            .join(format!("{}.reprise-new", item.name))
    };
    let copied = items.iter().try_for_each(|item| -> CliResult<()> {
        fs::create_dir_all(volume.join(item.folder))
            .map_err(Into::into)
            .and_then(|()| write_checked(&temporary(item), &item.bytes))
            .map_err(|e| format!("{}: {e}", item.path()).into())
    });
    let placed = copied.and_then(|()| {
        items.iter().try_for_each(|item| -> CliResult<()> {
            fs::rename(temporary(item), volume.join(item.folder).join(&item.name))
                .map_err(|e| format!("{}: {e}", item.path()).into())
        })
    });
    for item in items {
        let _ = fs::remove_file(temporary(item));
        // macOS keeps a file's extended attributes in a second file on FAT.
        for name in [item.name.clone(), format!("{}.reprise-new", item.name)] {
            let _ = fs::remove_file(volume.join(item.folder).join(format!("._{name}")));
        }
    }
    placed
}

#[cfg(test)]
mod tests {
    use super::*;

    struct Folder(PathBuf);

    impl Folder {
        fn new(name: &str) -> Self {
            let path =
                std::env::temp_dir().join(format!("reprise-volume-{name}-{}", std::process::id()));
            let _ = fs::remove_dir_all(&path);
            fs::create_dir_all(&path).unwrap();
            Self(path)
        }

        fn ipod(name: &str) -> Self {
            let folder = Self::new(name);
            for path in [FIRMWARE, EXTENSIONS, "iPod_Control"] {
                fs::create_dir_all(folder.0.join(path)).unwrap();
            }
            folder
        }

        fn file(&self, name: &str, bytes: &[u8]) -> String {
            let path = self.0.join(name);
            fs::write(&path, bytes).unwrap();
            path.to_str().unwrap().into()
        }

        fn names(&self, folder: &str) -> Vec<String> {
            let mut names: Vec<_> = fs::read_dir(self.0.join(folder))
                .unwrap()
                .map(|e| e.unwrap().file_name().into_string().unwrap())
                .collect();
            names.sort();
            names
        }
    }

    impl Drop for Folder {
        fn drop(&mut self) {
            let _ = fs::remove_dir_all(&self.0);
        }
    }

    fn loader(serial: u8) -> Vec<u8> {
        let mut bytes = vec![0; LOADER_BYTES];
        bytes[LOADER_IDENTITY[0].start] = serial;
        bytes
    }

    #[test]
    fn restart_on_eject_requires_support_and_cancels_on_failure() {
        let ipod = Folder::ipod("restart");
        let root = &ipod.0;
        let path = root.join(REBOOT_REQUEST);
        fs::create_dir_all(path.parent().unwrap()).unwrap();
        assert!(!supports_eject_restart(root));
        ipod.file(
            "Reprise/Firmware/reprise.bin",
            b"iPod_Control\\Device\\RepriseReboot1.req\0",
        );
        assert!(supports_eject_restart(root));
        assert!(request_restart(root, |_| {
            assert_eq!(fs::read(&path).unwrap(), b"RBR1");
            Err("busy".into())
        })
        .is_err());
        assert!(!path.exists());
        request_restart(root, |_| Ok(())).unwrap();
        assert_eq!(fs::read(&path).unwrap(), b"RBR1");
        fs::write(&path, b"other").unwrap();
        assert!(request_restart(root, |_| panic!()).is_err());
        assert_eq!(fs::read(path).unwrap(), b"other");
    }

    #[test]
    fn files_go_to_their_folders_and_others_are_refused() {
        let source = Folder::new("names");
        let items = read_items(&[
            source.file("reprise.bin", b"87021.0 core"),
            source.file("loader.bin", &loader(1)),
            source.file("flac.rvx", b"RVX0 flac"),
            source.file("dark.rvt", b"RVT0 dark"),
        ])
        .unwrap();
        assert_eq!(
            items.iter().map(Item::path).collect::<Vec<_>>(),
            [
                "/Reprise/Firmware/reprise.bin",
                "/Reprise/Firmware/loader.bin",
                "/Reprise/Extensions/flac.rvx",
                "/Reprise/Themes/dark.rvt",
            ]
        );
        assert_eq!(
            items.iter().map(Item::needs_restart).collect::<Vec<_>>(),
            [true, true, true, false]
        );
        for (name, bytes) in [
            ("notes.txt", &b"RVX0"[..]),
            ("core.bin", b"87021.0"),
            (".rvx", b"RVX0"),
            ("._flac.rvx", b"RVX0"),
            ("theme.rvx", b"RVT0"),
            ("empty.rvt", b""),
            ("loader.bin", b"short"),
            ("reprise.bin", b"RVX0"),
        ] {
            let path = source.file(name, bytes);
            assert!(read_items(&[path]).is_err(), "{name}");
        }
        let twice = source.file("flac.rvx", b"RVX0");
        assert!(read_items(&[twice.clone(), twice]).is_err());
        assert!(read_items(&["missing.rvx".into()]).is_err());
    }

    #[test]
    fn install_replaces_files_and_leaves_nothing_else() {
        let (source, ipod) = (Folder::new("source"), Folder::ipod("ipod"));
        fs::write(ipod.0.join(EXTENSIONS).join("flac.rvx"), b"RVX0 old").unwrap();
        fs::write(ipod.0.join(EXTENSIONS).join("._flac.rvx"), b"x").unwrap();
        fs::write(ipod.0.join(EXTENSIONS).join("opus.rvx"), b"RVX0 opus").unwrap();
        let items = read_items(&[
            source.file("flac.rvx", b"RVX0 new"),
            source.file("dark.rvt", b"RVT0 dark"),
        ])
        .unwrap();
        install(&ipod.0, &items).unwrap();
        assert_eq!(ipod.names(EXTENSIONS), ["flac.rvx", "opus.rvx"]);
        assert_eq!(ipod.names(THEMES), ["dark.rvt"]);
        assert_eq!(
            fs::read(ipod.0.join(EXTENSIONS).join("flac.rvx")).unwrap(),
            b"RVX0 new"
        );
    }

    #[test]
    fn a_failed_copy_keeps_every_installed_file() {
        let (source, ipod) = (Folder::new("source2"), Folder::ipod("ipod2"));
        fs::write(ipod.0.join(EXTENSIONS).join("flac.rvx"), b"RVX0 old").unwrap();
        // A file in place of the themes folder makes the second copy fail.
        fs::write(ipod.0.join(THEMES), b"").unwrap();
        let items = read_items(&[
            source.file("flac.rvx", b"RVX0 new"),
            source.file("dark.rvt", b"RVT0 dark"),
        ])
        .unwrap();
        let error = install(&ipod.0, &items).unwrap_err().to_string();
        assert!(error.contains("/Reprise/Themes/dark.rvt"), "{error}");
        assert_eq!(ipod.names(EXTENSIONS), ["flac.rvx"]);
        assert_eq!(
            fs::read(ipod.0.join(EXTENSIONS).join("flac.rvx")).unwrap(),
            b"RVX0 old"
        );
    }

    #[test]
    fn a_loader_of_another_ipod_is_refused() {
        let (source, ipod) = (Folder::new("source3"), Folder::ipod("ipod3"));
        let installed = ipod.0.join(FIRMWARE).join(LOADER);
        let mut newer = loader(1);
        newer[0] = 7;
        let items = read_items(&[source.file(LOADER, &newer)]).unwrap();
        assert!(install(&ipod.0, &items).is_err());
        fs::write(&installed, loader(2)).unwrap();
        let error = install(&ipod.0, &items).unwrap_err().to_string();
        assert!(error.contains("another iPod"), "{error}");
        assert_eq!(fs::read(&installed).unwrap(), loader(2));
        fs::write(&installed, loader(1)).unwrap();
        install(&ipod.0, &items).unwrap();
        assert_eq!(fs::read(&installed).unwrap(), newer);
    }

    #[test]
    fn one_volume_is_found_and_several_need_a_choice() {
        let (ipod, other) = (Folder::ipod("ipod4"), Folder::new("other4"));
        let path = ipod.0.to_str().unwrap();
        assert_eq!(find(Some(path)).unwrap(), Some(ipod.0.clone()));
        assert_eq!(find(other.0.to_str()).unwrap(), None);
        assert_eq!(only(vec![]).unwrap(), None);
        assert_eq!(only(vec!["/a".into()]).unwrap(), Some("/a".into()));
        let error = only(vec!["/a".into(), "/b".into()]).unwrap_err();
        assert!(error.to_string().ends_with("/a, /b"), "{error}");
    }

    #[test]
    fn the_drive_is_read_from_udisks() {
        let text = "/org/freedesktop/UDisks2/block_devices/sdb2:\n  \
                    org.freedesktop.UDisks2.Block:\n    \
                    Device:                     /dev/sdb2\n    \
                    Drive:                      '/org/freedesktop/UDisks2/drives/Apple_iPod_1'\n";
        assert_eq!(
            parse_drive(text),
            Some("/org/freedesktop/UDisks2/drives/Apple_iPod_1")
        );
        assert_eq!(parse_drive("    Drive:       '/'\n"), None);
    }

    #[test]
    fn mounts_are_read_with_their_escapes() {
        let mounts = parse_mounts(
            "sysfs /sys sysfs rw 0 0\n\
             /dev/nvme0n1p2 / ext4 rw 0 0\n\
             /dev/sdb2 /media/me/Anna's\\040iPod vfat rw,uid=1000 0 0\n",
        );
        assert_eq!(
            mounts,
            [
                ("/dev/nvme0n1p2".into(), PathBuf::from("/")),
                ("/dev/sdb2".into(), PathBuf::from("/media/me/Anna's iPod")),
            ]
        );
    }
}
