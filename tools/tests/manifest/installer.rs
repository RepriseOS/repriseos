// SPDX-License-Identifier: GPL-3.0-only
// Runs parse() of the installer's package.rs on the packages named on the
// command line. EXTENSIONS_RS names a file test_manifest_lists.py writes: the
// two items package.rs takes from the installer's extensions/mod.rs, and
// `mod package` with the path of the unchanged package.rs.
#![allow(dead_code)]

mod extensions {
    include!(env!("EXTENSIONS_RS"));
}

fn main() {
    for path in std::env::args().skip(1) {
        match extensions::package::parse(&std::fs::read(&path).unwrap()) {
            Ok(p) => println!(
                "ok|{}|{}|{}|{}|{:#x}|{:#x}|{}|{:#x}",
                p.id,
                p.name,
                p.version,
                p.requires.join(","),
                p.minimum,
                p.sdk,
                p.library,
                p.target
            ),
            Err(error) => println!("error|{error}"),
        }
    }
}
