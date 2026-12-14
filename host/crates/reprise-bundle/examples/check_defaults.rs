// SPDX-License-Identifier: GPL-3.0-only
//! Release gate for downloadable defaults. No RVX files are needed here.
use reprise_bundle::{
    catalog::{public_key, Catalog},
    VerifiedBundle,
};
use std::{collections::BTreeSet, env, fs, path::Path};

fn main() -> Result<(), Box<dyn std::error::Error>> {
    let args: Vec<_> = env::args_os().collect();
    let [_, zip, index, sig] = args.as_slice() else {
        return Err("Usage: check_defaults <firmware.zip> <catalog.json> <catalog.sig>".into());
    };
    let bundle = VerifiedBundle::load_local_zip(Path::new(zip), env!("CARGO_PKG_VERSION"))?;
    let policy = bundle.extension_defaults()?;
    let target = policy.target(&bundle.manifest().version)?;
    let key = public_key(&env::var("CATALOG_PUBLIC_KEY")?)?;
    let mut signed = fs::read(sig)?;
    signed.extend(fs::read(index)?);
    let catalog = Catalog::verified(&key, &signed)?;
    let selected = catalog.select(Some(&target), &BTreeSet::new());
    let packages = policy.required(&selected)?;
    println!("Verified catalog revision {}", catalog.revision);
    for id in packages {
        println!("{id} {}", selected[&id].version);
    }
    Ok(())
}
