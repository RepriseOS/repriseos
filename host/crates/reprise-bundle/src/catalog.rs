// SPDX-License-Identifier: GPL-3.0-only
//! Signed extension catalog and compatibility rules shared by release CI and the installer.
use base64::{engine::general_purpose::STANDARD, Engine};
use ed25519_dalek::{Signature, VerifyingKey};
use semver::Version;
use serde::{Deserialize, Serialize};
use serde_json::Value;
use std::collections::{BTreeMap, BTreeSet};

type Result<T> = std::result::Result<T, String>;
const MAX_PACKAGE: usize = 16 * 1024 * 1024;

fn valid_id(id: &str) -> bool {
    id.len() <= 32
        && id.as_bytes().first().is_some_and(u8::is_ascii_lowercase)
        && id
            .bytes()
            .all(|b| b.is_ascii_lowercase() || b.is_ascii_digit() || matches!(b, b'-' | b'_'))
}

pub fn public_key(pem: &str) -> Result<VerifyingKey> {
    let der = STANDARD
        .decode(
            pem.lines()
                .filter(|l| !l.starts_with("---"))
                .collect::<String>(),
        )
        .map_err(|e| e.to_string())?;
    let raw = der
        .strip_prefix(&[48, 42, 48, 5, 6, 3, 43, 101, 112, 3, 33, 0])
        .ok_or("Expected Ed25519 catalog public key")?;
    VerifyingKey::try_from(raw).map_err(|e| e.to_string())
}

#[derive(Deserialize)]
pub struct Catalog {
    schema_version: u32,
    pub revision: u64,
    pub extensions: Vec<Listing>,
}

#[derive(Deserialize)]
pub struct Listing {
    pub id: String,
    pub releases: Vec<Release>,
    #[serde(flatten)]
    pub fields: BTreeMap<String, Value>,
}

#[derive(Deserialize, Serialize)]
pub struct Asset {
    pub url: String,
    pub sha256: String,
    pub size: usize,
}

#[derive(Deserialize, Serialize, Default)]
struct Policy {
    #[serde(default)]
    minimum_versions: BTreeMap<String, String>,
    #[serde(default)]
    exclude_repriseos: Vec<String>,
    #[serde(default)]
    conflicts: Vec<String>,
    withdrawn: Option<String>,
}

#[derive(Deserialize, Serialize)]
pub struct Rvx {
    pub sdk: String,
    pub manifest_version: u32,
    imports: BTreeMap<String, Vec<String>>,
    exports: Vec<String>,
}

#[derive(Deserialize, Serialize)]
pub struct Release {
    pub version: String,
    pub package: Asset,
    pub requires: Vec<String>,
    category: String,
    pub api: String,
    pub firmware_id: String,
    channel: String,
    status: String,
    pub rvx: Rvx,
    min_repriseos: Option<String>,
    #[serde(default)]
    policy: Policy,
    #[serde(flatten)]
    pub fields: BTreeMap<String, Value>,
}

pub struct Target {
    pub api: u32,
    pub floor: u32,
    pub firmware: u32,
    pub version: Option<Version>,
}

pub fn api(text: &str) -> Option<u32> {
    let (a, b) = text.split_once('.')?;
    Some((a.parse::<u16>().ok()? as u32) << 16 | b.parse::<u16>().ok()? as u32)
}

fn version(text: &str) -> Result<Version> {
    Version::parse(text).map_err(|_| format!("Invalid catalog version {text}"))
}

impl Release {
    pub fn library(&self) -> bool {
        self.category == "library"
    }

    pub fn eligible(&self) -> bool {
        self.eligible_for(false)
    }

    fn eligible_for(&self, beta: bool) -> bool {
        self.status == "available"
            && (self.channel == "stable" || beta && self.channel == "beta")
            && self.policy.withdrawn.is_none()
    }

    fn matches(&self, target: &Target) -> bool {
        let minimum = api(&self.api).unwrap();
        let sdk = api(&self.rvx.sdk).unwrap();
        if self.firmware_id != format!("{:08x}", target.firmware)
            || minimum >> 16 != target.api >> 16
            || minimum > target.api
            || sdk < target.floor
        {
            return false;
        }
        if let Some(os) = &target.version {
            if self
                .min_repriseos
                .as_ref()
                .is_some_and(|v| os.cmp_precedence(&version(v).unwrap()).is_lt())
                || self
                    .policy
                    .exclude_repriseos
                    .iter()
                    .any(|v| os.cmp_precedence(&version(v).unwrap()).is_eq())
            {
                return false;
            }
        }
        true
    }

    pub fn accepts(&self, id: &str, library: &Release) -> bool {
        let hash = id.bytes().fold(2166136261u32, |h, b| {
            (h ^ u32::from(b)).wrapping_mul(16777619)
        });
        library.library()
            && self
                .policy
                .minimum_versions
                .get(id)
                .is_none_or(|v| version(&library.version).unwrap() >= version(v).unwrap())
            && self
                .rvx
                .imports
                .get(&format!("{hash:08x}"))
                .is_none_or(|names| names.iter().all(|n| library.rvx.exports.contains(n)))
    }

    pub fn conflicts(&self, id: &str) -> bool {
        self.policy.conflicts.iter().any(|v| v == id)
    }
}

pub type Selection<'a> = BTreeMap<String, &'a Release>;

impl Catalog {
    pub fn verified(key: &VerifyingKey, bytes: &[u8]) -> Result<Catalog> {
        let (sig, raw) = bytes
            .split_at_checked(64)
            .ok_or("Short catalog signature")?;
        key.verify_strict(raw, &Signature::from_slice(sig).map_err(|e| e.to_string())?)
            .map_err(|_| "Extension catalog signature mismatch")?;
        Catalog::parse(raw)
    }

    fn parse(raw: &[u8]) -> Result<Self> {
        let mut catalog: Self =
            serde_json::from_slice(raw).map_err(|e| format!("Invalid extension catalog: {e}"))?;
        if catalog.schema_version != 2 || catalog.revision == 0 || catalog.extensions.is_empty() {
            return Err("Missing or unsupported extension catalog".into());
        }
        let mut ids = BTreeSet::new();
        for entry in &mut catalog.extensions {
            let id = &entry.id;
            if !valid_id(id) || !ids.insert(id.clone()) || entry.releases.is_empty() {
                return Err(format!("Invalid or duplicate catalog ID {id}"));
            }
            let mut versions = BTreeSet::new();
            for r in &entry.releases {
                let p = &r.package;
                let v = version(&r.version)?;
                let minimum = api(&r.api).ok_or("Invalid RVX API")?;
                let sdk = api(&r.rvx.sdk).ok_or("Invalid RVX SDK")?;
                if !versions.insert(v)
                    || minimum >> 16 != sdk >> 16
                    || minimum > sdk
                    || !matches!(r.rvx.manifest_version, 4 | 5)
                    || p.size == 0
                    || p.size > MAX_PACKAGE
                    || p.sha256.len() != 64
                    || !p.sha256.bytes().all(|b| b.is_ascii_hexdigit())
                    || p.url != format!("assets/{id}/{}/{id}.rvx", p.sha256)
                    || r.library() && !r.requires.is_empty()
                {
                    return Err(format!("Invalid release metadata for {id}"));
                }
                for v in r
                    .min_repriseos
                    .iter()
                    .chain(&r.policy.exclude_repriseos)
                    .chain(r.policy.minimum_versions.values())
                {
                    version(v)?;
                }
            }
            entry
                .releases
                .sort_by_cached_key(|r| std::cmp::Reverse(version(&r.version).unwrap()));
        }
        Ok(catalog)
    }

    pub fn identify(&self, id: &str, hash: &str) -> Option<&Release> {
        self.extensions
            .iter()
            .find(|e| e.id == id)?
            .releases
            .iter()
            .find(|r| r.package.sha256 == hash)
    }

    /// The extension that takes the place of the deprecated `id`.
    pub fn replacement(&self, id: &str) -> Option<&str> {
        let find = |id: &str| self.extensions.iter().find(|e| e.id == id);
        let deprecated = |e: &Listing| e.fields.get("deprecated").is_some_and(|v| !v.is_null());
        let entry = find(id).filter(|e| deprecated(e))?;
        let new = find(entry.fields.get("replacement")?.as_str()?)?;
        (!deprecated(new)).then_some(new.id.as_str())
    }

    pub fn select(&self, target: Option<&Target>, installed: &BTreeSet<String>) -> Selection<'_> {
        let beta = target
            .and_then(|t| t.version.as_ref())
            .is_some_and(|v| !v.pre.is_empty());
        let mut selected = Selection::new();
        // RVX libraries cannot import other extension libraries.
        for library in [true, false] {
            for entry in &self.extensions {
                let candidate = entry.releases.iter().find(|r| {
                    r.library() == library
                        && r.eligible_for(beta)
                        && target.is_none_or(|t| r.matches(t))
                        && !installed.iter().any(|id| r.conflicts(id))
                        && r.requires
                            .iter()
                            .all(|id| selected.get(id).is_some_and(|lib| r.accepts(id, lib)))
                });
                if let Some(r) = candidate {
                    selected.insert(entry.id.clone(), r);
                }
            }
        }
        selected
    }
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Defaults {
    api: u32,
    minimum_sdk: u32,
    firmware_id: u32,
    pub defaults: Vec<String>,
    /// The generation of each default that joined after the first one.
    #[serde(default)]
    added: BTreeMap<String, u32>,
}

impl Defaults {
    /// The newest generation of defaults.
    pub fn generation(&self) -> u32 {
        self.added.values().copied().max().unwrap_or(1)
    }

    /// The defaults that joined after generation `offered`.
    pub fn since(&self, offered: u32) -> impl Iterator<Item = &String> {
        self.added
            .iter()
            .filter(move |(_, generation)| **generation > offered)
            .map(|(id, _)| id)
    }

    pub fn required(&self, selected: &Selection<'_>) -> Result<BTreeSet<String>> {
        let mut packages = BTreeSet::new();
        for id in &self.defaults {
            let release = selected
                .get(id)
                .filter(|r| !r.library())
                .ok_or_else(|| format!("No compatible default extension for {id}"))?;
            packages.insert(id.clone());
            packages.extend(release.requires.iter().cloned());
        }
        for id in &packages {
            let release = selected
                .get(id)
                .ok_or_else(|| format!("Missing dependency {id}"))?;
            if let Some(other) = packages.iter().find(|other| release.conflicts(other)) {
                return Err(format!("{id} conflicts with {other}"));
            }
        }
        Ok(packages)
    }

    pub fn target(&self, os: &str) -> Result<Target> {
        let v = version(os)?;
        Ok(Target {
            api: self.api,
            floor: self.minimum_sdk,
            firmware: self.firmware_id,
            version: (v.major != 0 || v.minor != 0 || v.patch != 0).then_some(v),
        })
    }
}

impl crate::VerifiedBundle {
    pub fn extension_defaults(&self) -> crate::Result<Defaults> {
        let policy: Defaults = serde_json::from_slice(self.file("extension_defaults", "policy")?)?;
        let data = self.file("osos", "data")?;
        let magic = b"RepriseRVX1\0";
        let record = data
            .windows(magic.len())
            .position(|w| w == magic)
            .and_then(|pos| data.get(pos + magic.len()..pos + magic.len() + 8));
        let expected = [policy.api.to_le_bytes(), policy.firmware_id.to_le_bytes()].concat();
        let unique: BTreeSet<_> = policy.defaults.iter().collect();
        if record != Some(expected.as_slice())
            || policy.minimum_sdk > policy.api
            || policy.minimum_sdk >> 16 != policy.api >> 16
            || policy.defaults.len() != unique.len()
            || unique.is_empty()
            || unique.len() > 200
            || unique.iter().any(|id| !valid_id(id))
            || policy
                .added
                .iter()
                .any(|(id, generation)| !unique.contains(id) || !(2..=999).contains(generation))
        {
            return Err(crate::invalid(
                "Invalid extension defaults or RVX capability mismatch",
            ));
        }
        Ok(policy)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;
    fn record(id: &str, v: &str, sdk: &str) -> Value {
        let sha = "a".repeat(64);
        json!({"version":v,"package":{"size":20,"sha256":sha,"url":format!("assets/{id}/{sha}/{id}.rvx")},
        "status":"available","channel":"stable","api":"2.12","firmware_id":"660eb6ff",
        "category":"system","requires":[],"rvx":{"sdk":sdk,"manifest_version":5,"imports":{},"exports":[]}})
    }

    #[test]
    fn defaults_know_which_generation_they_joined() {
        let policy =
            json!({"api":1,"minimum_sdk":1,"firmware_id":1,"defaults":["old","new","newer"]});
        let first: Defaults = serde_json::from_value(policy.clone()).unwrap();
        assert_eq!((first.generation(), first.since(1).count()), (1, 0));
        let mut policy = policy;
        policy["added"] = json!({"new":2,"newer":3});
        let later: Defaults = serde_json::from_value(policy).unwrap();
        assert_eq!(later.generation(), 3);
        assert_eq!(later.since(1).collect::<Vec<_>>(), ["new", "newer"]);
        assert_eq!(later.since(2).collect::<Vec<_>>(), ["newer"]);
        assert_eq!(later.since(3).count(), 0);
    }

    fn document(revision: u64) -> Value {
        let mut withdrawn = record("app", "3.0.0", "2.20");
        withdrawn["status"] = json!("withdrawn");
        let mut beta = record("app", "4.0.0", "2.20");
        beta["channel"] = json!("beta");
        let mut future = record("app", "5.0.0", "2.21");
        future["api"] = json!("2.21");
        let mut lib = record("lib", "1.0.0", "2.20");
        lib["category"] = json!("library");
        let mut dependent = record("app", "2.0.0", "2.20");
        dependent["requires"] = json!(["lib"]);
        dependent["policy"] = json!({"minimum_versions":{"lib":"1.0.1"}});
        json!({"schema_version":2,"revision":revision,"extensions":[
        {"id":"app","releases":[record("app","1.9.0","2.12"),future,record("app","1.10.0","2.20"),withdrawn,beta,dependent]},
        {"id":"lib","releases":[lib]}]})
    }

    fn target() -> Target {
        Target {
            api: 0x20014,
            floor: 0x2000c,
            firmware: 0x660eb6ff,
            version: Some(Version::new(0, 6, 0)),
        }
    }

    #[test]
    fn default_set_requires_a_compatible_library_and_rejects_conflicts() {
        let defaults = Defaults {
            api: target().api,
            minimum_sdk: target().floor,
            firmware_id: target().firmware,
            added: BTreeMap::new(),
            defaults: vec!["app".into()],
        };
        let resolve = |doc: &Value| {
            let catalog = Catalog::parse(&serde_json::to_vec(doc).unwrap()).unwrap();
            let selected = catalog.select(Some(&target()), &BTreeSet::new());
            defaults.required(&selected)
        };
        let mut doc = document(1);
        let mut app = doc["extensions"][0]["releases"][5].take();
        app["rvx"]["imports"] = json!({"324cbfac":["render"]});
        doc["extensions"][0]["releases"] = json!([app]);
        assert!(resolve(&doc).is_err());
        let lib = &mut doc["extensions"][1]["releases"][0];
        lib["version"] = json!("1.0.1");
        assert!(resolve(&doc).is_err());
        doc["extensions"][1]["releases"][0]["rvx"]["exports"] = json!(["render"]);
        assert_eq!(
            resolve(&doc).unwrap(),
            BTreeSet::from(["app".into(), "lib".into()])
        );
        doc["extensions"][1]["releases"][0]["policy"] = json!({"conflicts":["app"]});
        assert!(resolve(&doc).is_err());
        doc["extensions"][1]["releases"][0]["rvx"]["sdk"] = json!("2.6");
        doc["extensions"][1]["releases"][0]["api"] = json!("2.6");
        doc["extensions"][1]["releases"][0]["policy"] = json!({});
        assert!(resolve(&doc).is_err());
    }

    #[test]
    fn listing_fields_keep_the_deprecation_and_replacement() {
        let mut doc = document(1);
        doc["extensions"][0]["deprecated"] = json!("Renamed.");
        doc["extensions"][0]["replacement"] = json!("lib");
        let catalog = Catalog::parse(&serde_json::to_vec(&doc).unwrap()).unwrap();
        let fields = &catalog.extensions[0].fields;
        assert_eq!(fields["deprecated"], "Renamed.");
        assert_eq!(fields["replacement"], "lib");
        assert_eq!(catalog.replacement("app"), Some("lib"));
        assert_eq!(catalog.replacement("lib"), None);
        doc["extensions"][1]["deprecated"] = json!("Gone.");
        let catalog = Catalog::parse(&serde_json::to_vec(&doc).unwrap()).unwrap();
        assert_eq!(catalog.replacement("app"), None);
    }

    #[test]
    fn prerelease_targets_also_resolve_beta_packages_and_libraries() {
        let mut doc = document(1);
        let mut beta = target();
        beta.version = Some(Version::parse("0.6.0-beta.1").unwrap());
        doc["extensions"][0]["releases"][4]["requires"] = json!(["lib"]);
        doc["extensions"][1]["releases"][0]["channel"] = json!("beta");
        let resolve = |doc: &Value, target: Option<&Target>| {
            let catalog = Catalog::parse(&serde_json::to_vec(doc).unwrap()).unwrap();
            catalog.select(target, &BTreeSet::new())["app"]
                .version
                .clone()
        };
        assert_eq!(resolve(&doc, Some(&beta)), "4.0.0");
        assert_eq!(resolve(&doc, Some(&target())), "1.10.0");
        assert_eq!(resolve(&doc, None), "5.0.0");
        doc["extensions"][1]["releases"][0]["channel"] = json!("nightly");
        assert_eq!(resolve(&doc, Some(&beta)), "1.10.0");
    }

    #[test]
    fn selects_latest_compatible_stable_and_library() {
        let mut doc = document(1);
        let resolve = |d: &Value| {
            let catalog = Catalog::parse(&serde_json::to_vec(d).unwrap()).unwrap();
            let selection = catalog.select(Some(&target()), &BTreeSet::new());
            selection["app"].version.clone()
        };
        assert_eq!(resolve(&doc), "1.10.0");
        doc["extensions"][1]["releases"][0]["version"] = json!("1.0.1");
        assert_eq!(resolve(&doc), "2.0.0");
        doc["extensions"][0]["releases"][5]["policy"]["exclude_repriseos"] = json!(["0.6.0"]);
        doc["extensions"][0]["releases"][2]["min_repriseos"] = json!("0.6.1");
        assert_eq!(resolve(&doc), "1.9.0");
    }
}
