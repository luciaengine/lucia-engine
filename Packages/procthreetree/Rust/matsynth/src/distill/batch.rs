// SPDX-License-Identifier: MPL-2.0
//! Which maps make up a material, for one or for a whole folder of them.
use super::json::{self, Json};
use super::read::file_name;
use super::*;
use std::collections::BTreeMap;
use std::path::{Path, PathBuf};

/// Words in file names that say what a map holds, as scan libraries and labs write them.
const NORMAL: &str = "nor norm nrm nrml normal normals norgl normalgl normalogl normalopengl nordx \
                      normaldx normaldirectx";
const ROUGH: &str = "rgh rough roughness";
const HEIGHT: &str = "hgt height heights heightfield depth depths disp displ displace displacement";
/// Those of a DirectX normal map, whose y points down.
const DIRECTX: &str = "dx directx nordx normaldx normaldirectx";
/// Those of pictures that are no use here. After `rough` they tell that it is only part of the
/// material's name, as in `green_rough_planks_diff`.
const OTHER: &str = "diff diffuse col color basecolor albedo ao occlusion ambientocclusion arm \
                     bump metal metallic metalness spec specular gloss opacity mask";
/// Extensions looked for in a folder. Of two files for the same map, the one that comes first here
/// counts: plain numbers, then TIFF, which can hold them as well, then pictures, with those that
/// lose detail last. Without a size, a `bin` may be a mesh. OpenEXR cannot be read, but should not
/// be missed either.
const KINDS: [&str; 16] = [
    "pfm", "raw", "f32", "csv", "tif", "tiff", "pgm", "ppm", "pnm", "png", "bmp", "jpg", "jpeg",
    "webp", "bin", "exr",
];
/// What an entry of a manifest can say.
const KEYS: [&str; 11] = [
    "name",
    "size_m",
    "height_scale_m",
    "height",
    "normal",
    "linearize_normal",
    "rough",
    "width",
    "height_px",
    "source",
    "license",
];

/// One material to measure.
#[derive(Debug, Clone, PartialEq)]
pub struct Job {
    /// Its name.
    pub name: String,
    /// Width of the patch in metres.
    pub size_m: f64,
    /// Metres to one unit of the height map.
    pub height_scale_m: f64,
    /// Height map.
    pub height: Option<PathBuf>,
    /// OpenGL normal map, or a DirectX one if its name says so (`_nor_dx`, `_NormalDX`).
    pub normal: Option<PathBuf>,
    /// Whether the normal map is sRGB-encoded.
    pub linearize_normal: bool,
    /// Linear roughness map, from 0 to 1.
    pub rough: Option<PathBuf>,
    /// Size of the maps that are RAW files.
    pub raw_size: read::RawSize,
    /// Maps are halved until no side is longer than this (0: never).
    pub max_dim: usize,
    /// Where the maps came from.
    pub source: String,
    /// License tag, one of [`LICENSES`].
    pub license: String,
    /// What was wrong with its maps before they were read. It ends up in the profile.
    pub warnings: Vec<String>,
}

impl Default for Job {
    fn default() -> Self {
        Job {
            name: "sample".into(),
            size_m: 1.0,
            height_scale_m: 1.0,
            height: None,
            normal: None,
            linearize_normal: false,
            rough: None,
            raw_size: (None, None),
            max_dim: 256,
            source: String::new(),
            license: String::new(),
            warnings: Vec::new(),
        }
    }
}

impl Job {
    /// Read the maps and measure them.
    pub fn run(&self) -> Result<Profile, String> {
        let license = license(&self.license)?;
        let (mut height, mut normal, mut rough) = (None, None, None);
        let (mut notes, mut warnings) = (Vec::new(), self.warnings.clone());
        if let Some(p) = &self.height {
            let (map, warning) = read::heights(p, self.raw_size)?;
            warnings.extend(warning);
            height = Some(map.map(|v| v * self.height_scale_m).fit(self.max_dim, mean4));
        }
        if let Some(p) = &self.normal {
            let n = read::normals(p, self.raw_size, self.linearize_normal)?;
            // Halving mixes normals, not slopes, so this has to come first.
            let climb = climb(&n.map);
            let map = n.map.fit(self.max_dim, mean4_normal);
            // One that was read the wrong way leans because of that.
            let leans =
                || Some(format!("normal_map_leans ({}): {}", file_name(p), leaning(&map, climb)?));
            warnings.extend(n.warning.or_else(leans));
            notes = n.notes;
            normal = Some(map);
        }
        if let Some(p) = &self.rough {
            rough = Some(read::roughness(p, self.raw_size)?.fit(self.max_dim, mean4));
        }

        let measured =
            measure(&self.name, self.size_m, height.as_ref(), normal.as_ref(), rough.as_ref())
                .map_err(|e| format!("{}: {e}", self.name))?;
        Ok(Profile {
            source: self.source.clone(),
            license: license.into(),
            notes: notes.into_iter().chain(measured.notes).collect(),
            warnings,
            ..measured
        })
    }
}

/// The materials in a manifest, or in a folder: those its `manifest.json` lists, else all whose
/// maps can be told by their names. `base` fills in what they do not say.
pub fn jobs(path: &Path, base: &Job) -> Result<Vec<Job>, String> {
    let base = Job { height: None, normal: None, rough: None, ..base.clone() };
    let list = if path.is_dir() { path.join("manifest.json") } else { path.to_path_buf() };
    let jobs = if list.is_file() {
        manifest(&list, &base).map_err(|e| format!("{}: {e}", list.display()))?
    } else if path.is_dir() {
        // Folders further down are passed over if they cannot be read. Not this one.
        std::fs::read_dir(path).map_err(|e| format!("{}: {e}", path.display()))?;
        discover(path, &base)
    } else {
        return Err(format!("Batch path does not exist: {}", path.display()));
    };
    if jobs.is_empty() {
        return Err(format!(
            "No distillable material maps found in {}: names such as rock_height.png, \
             rock_normal.png and rock_rough.png say what a map holds",
            path.display()
        ));
    }
    let mut files = BTreeMap::new();
    for job in &jobs {
        let (name, file) = (&job.name, safe_name(&job.name));
        // Many disks do not tell capitals from small letters.
        if let Some(other) = files.insert(file.to_ascii_lowercase(), name) {
            return Err(format!("'{other}' and '{name}' would both be written to {file}.mstat"));
        }
        if job.license.is_empty() {
            return Err(format!("Missing --license for batch entry '{name}'"));
        }
        license(&job.license).map_err(|e| format!("{name}: {e}"))?;
    }
    Ok(jobs)
}

/// Read a manifest: a list of materials, or an object with that list as `entries`. Paths in it
/// start from its own folder.
fn manifest(path: &Path, base: &Job) -> Result<Vec<Job>, String> {
    let text = std::fs::read_to_string(path).map_err(|e| e.to_string())?;
    let mut list = json::parse(&text)?;
    if let Json::Object(o) = &mut list
        && let Some(entries) = o.remove("entries")
    {
        // The list itself may have a name.
        if let Some(key) = o.keys().find(|k| *k != "name" && KEYS.contains(&k.as_str())) {
            return Err(format!(
                "\"{key}\" beside \"entries\" does nothing: say it in each entry, and only there"
            ));
        }
        list = entries;
    }
    let Json::List(entries) = list else {
        return Err("a manifest is a list, or an object with a list called \"entries\"".into());
    };
    if entries.is_empty() {
        return Err("it lists no materials".into());
    }
    let folder = path.parent().unwrap_or(Path::new(""));
    let mut base = base.clone();
    if base.source.is_empty() {
        base.source = file_name(path).into();
    }
    entries
        .iter()
        .enumerate()
        .map(|(i, e)| entry(e, folder, &base).map_err(|e| format!("entry {}: {e}", i + 1)))
        .collect()
}

/// One material of a manifest.
fn entry(entry: &Json, folder: &Path, base: &Job) -> Result<Job, String> {
    let Json::Object(entry) = entry else { return Err("not an object".into()) };
    if let Some(key) = entry.keys().find(|k| !KEYS.contains(&k.as_str())) {
        return Err(format!("unknown \"{key}\", expected {}", KEYS.join(", ")));
    }
    let get = |key: &str| entry.get(key).filter(|v| **v != Json::Null);
    let text = |key: &str| match get(key) {
        None => Ok(None),
        Some(Json::Text(t)) => Ok(Some(t.clone())),
        Some(_) => Err(format!("\"{key}\" must be text")),
    };
    let number = |key: &str| {
        match get(key) {
            None => Ok(None),
            Some(Json::Number(v)) => Ok(Some(*v)),
            Some(Json::Text(t)) => t.trim().parse().map(Some).map_err(|_| ()),
            Some(_) => Err(()),
        }
        .map_err(|()| format!("\"{key}\" must be a number"))
    };
    let texels = |key: &str| match get(key) {
        None => Ok(None),
        Some(Json::Number(v)) if v.fract() == 0.0 => Ok(Some(*v as i64)),
        Some(_) => Err(format!("\"{key}\" must be a whole number")),
    };
    let map = |key: &str| -> Result<Option<PathBuf>, String> {
        Ok(text(key)?.filter(|p| !p.is_empty()).map(|p| folder.join(p)))
    };
    Ok(Job {
        name: text("name")?.ok_or("\"name\" is missing")?,
        size_m: number("size_m")?.unwrap_or(base.size_m),
        height_scale_m: number("height_scale_m")?.unwrap_or(base.height_scale_m),
        height: map("height")?,
        normal: map("normal")?,
        linearize_normal: match get("linearize_normal") {
            None => base.linearize_normal,
            Some(Json::Bool(b)) => *b,
            Some(_) => return Err("\"linearize_normal\" must be true or false".into()),
        },
        rough: map("rough")?,
        raw_size: (texels("width")?.or(base.raw_size.0), texels("height_px")?.or(base.raw_size.1)),
        max_dim: base.max_dim,
        source: text("source")?.unwrap_or_else(|| base.source.clone()),
        // An entry that names no license on purpose must not get one from the command line.
        license: match entry.contains_key("license") {
            true => text("license")?.filter(|l| !l.is_empty()).ok_or("\"license\" is empty")?,
            false => base.license.clone(),
        },
        warnings: Vec::new(),
    })
}

/// Group the maps under a folder into materials. The maps in a subfolder make one material with
/// its name; the names of loose files say it up to where they say what the map holds.
fn discover(folder: &Path, base: &Job) -> Vec<Job> {
    let mut files = Vec::new();
    walk(folder, &mut files);
    // With a size for RAW files, a `bin` is one of them.
    let sized = base.raw_size.0.and(base.raw_size.1).is_some();
    let rank =
        |f: &Path| KINDS.iter().position(|k| is_a(f, k) || sized && *k == "raw" && is_a(f, "bin"));
    files.retain(|f| rank(f).is_some());
    files.sort();
    files.sort_by_key(|f| rank(f));
    let mut base = base.clone();
    if base.source.is_empty() {
        base.source = format!("local:{}", file_name(folder));
    }

    // The files for the height, the normal and the roughness map of each material.
    let mut found = BTreeMap::<String, [Vec<(PathBuf, Worth)>; 3]>::new();
    let mut tables = Vec::new();
    for file in files {
        let title = file.file_stem().unwrap_or_default().to_string_lossy();
        // On disks that are not its own macOS keeps a `._rock_height.png` beside `rock_height.png`.
        if title.starts_with("._") {
            continue;
        }
        let low = stem(&file);
        let [normal, rough, height] = [NORMAL, ROUGH, HEIGHT].map(|kind| last(&low, kind));
        // Beside another word for height, `z` says how high: `S12_height_z10um`. After one for
        // normals it is not a height.
        let z = || last(&low, "z").filter(|&z| normal.is_none_or(|n| z < n));
        let height = height.or_else(z);
        // No table holds normals, but a `S12_height_norm.csv` holds heights that were scaled.
        let (table, other) = (is_a(&file, "csv"), height.max(rough));
        let scaled = |at: usize| other.is_some() && words(&low[at + 1..]).next() == Some("norm");
        let normal = normal.filter(|&at| !table || Some(at) > other && !scaled(at));
        // A normal map may hold more in its alpha, and say so. Of the others the last word counts:
        // the material itself may be called rough.
        let (at, map) = match (normal, rough) {
            (Some(at), _) => (at, 1),
            (None, Some(at)) if rough > height => {
                let mut rest = words(&low[at + 1..]);
                let part = matches!(rest.next(), Some("rough" | "roughtexture"));
                if part && rest.any(|w| is(w, OTHER)) {
                    continue;
                }
                (at, 2)
            }
            _ => match height {
                Some(at) => (at, 0),
                None => continue,
            },
        };
        let mut parts = file.strip_prefix(folder).unwrap_or(&file).components();
        let (loose, name) = match (parts.next(), parts.next()) {
            (Some(sub), Some(_)) => (false, sub.as_os_str().to_string_lossy().into_owned()),
            _ => (true, title[..if at > 0 { at } else { title.len() }].to_string()),
        };
        if loose && table && map == 1 {
            tables.push((title.to_string(), name, file));
            continue;
        }
        // A table whose name goes on may only be about the map: `S12_height_stats.csv`.
        let about = words(&low[at + 1..]).nth(1).is_some();
        let worth = worth(&file, map, about);
        found.entry(name).or_default()[map].push((file, worth));
    }
    // Loose tables of normals belong to the material whose name is the longest start of theirs:
    // `S12` for `S12_height_normals.csv`.
    for (title, name, file) in tables {
        let begins = |other: &&String| {
            title.strip_prefix(other.as_str()).is_some_and(|rest| rest.starts_with('_'))
        };
        let material = found.keys().rfind(begins).cloned();
        let worth = worth(&file, 1, false);
        found.entry(material.unwrap_or(name)).or_default()[1].push((file, worth));
    }

    let inside = |f: &Path| f.strip_prefix(folder).unwrap_or(f).display().to_string();
    let mut jobs = Vec::new();
    for (name, maps) in found {
        let mut warnings = Vec::new();
        let sound = |map: usize| maps[map].iter().find(|(_, worth)| matches!(worth, Worth::Map));
        let few = |map: usize| maps[map].iter().find(|(_, worth)| matches!(worth, Worth::Few(_)));
        let exr = |map: usize| maps[map].iter().find(|(file, _)| is_a(file, "exr"));
        // Without a height or normal map, a line or a few heights have to do, but not beside an
        // OpenEXR height map. If there are none, the material is left to fail, which says why: on
        // an OpenEXR picture, or else on the first files.
        let lost = sound(0).or(sound(1)).is_none();
        let line = few(0).is_some() && exr(0).is_none();
        let open = [0, 1].into_iter().find(|map| exr(*map).is_some());
        let [height, normal, rough] = [0, 1, 2].map(|map| {
            let used = sound(map).or_else(|| match lost {
                true if line => few(map),
                true if open == Some(map) => exr(map),
                true if open.is_none() => maps[map].first(),
                _ => None,
            });
            if let Some((file, Worth::Few(why))) = used {
                warnings.push(format!("{} is used, but {why}", inside(file)));
            }
            let used = used.map(|(file, _)| file);
            for (file, worth) in maps[map].iter().filter(|(file, _)| Some(file) != used) {
                let why = match (worth, used) {
                    (Worth::Few(why) | Worth::Nothing(why), _)
                        if used.is_none() || !is_a(file, "exr") =>
                    {
                        why.clone()
                    }
                    (Worth::Map, Some(used)) if map != 1 || !twins(file, used) => {
                        format!("{} is used", inside(used))
                    }
                    // Beside the file that is used, OpenEXR ones do not matter, nor does its twin.
                    _ => continue,
                };
                warnings.push(format!("{} passed over: {why}", inside(file)));
            }
            used.cloned()
        });
        jobs.push(Job { name, height, normal, rough, warnings, ..base.clone() });
    }
    jobs
}

/// What a file is worth whose name says that it holds a map.
enum Worth {
    /// It is taken for that map.
    Map,
    /// It holds a line or a few numbers, for this reason no map.
    Few(String),
    /// It cannot be read, for this reason.
    Nothing(String),
}

/// What a file is worth as the height (0), normal (1) or roughness map (2) of a material. A table
/// that may only be `about` that map has to hold one.
fn worth(file: &Path, map: usize, about: bool) -> Worth {
    let held = match (map, is_a(file, "csv")) {
        _ if is_a(file, "exr") => return Worth::Nothing("OpenEXR pictures cannot be read".into()),
        (1, true) => return Worth::Nothing("normals cannot be read from a CSV".into()),
        (0, true) if about => read::heights(file, (None, None)).map(|(map, _)| map),
        (2, true) if about => read::roughness(file, (None, None)),
        _ => return Worth::Map,
    };
    match held {
        Ok(g) if g.w.min(g.h) >= 8 => Worth::Map,
        Ok(g) => Worth::Few(format!("{}x{} numbers are too few for a map", g.w, g.h)),
        // The warning names the file already.
        Err(e) => Worth::Nothing(e.replacen(&format!("{}: ", file.display()), "", 1)),
    }
}

/// Whether two files side by side hold the same normal map, one for OpenGL and one for DirectX.
fn twins(a: &Path, b: &Path) -> bool {
    let bare = |f: &Path| {
        let sides = ["directx", "opengl", "dx", "ogl", "gl", "_"];
        sides.iter().fold(stem(f), |name, side| name.replace(side, ""))
    };
    a.parent() == b.parent() && directx(a) != directx(b) && bare(a) == bare(b)
}

/// The name of a file in small letters, without its extension.
fn stem(file: &Path) -> String {
    file.file_stem().unwrap_or_default().to_string_lossy().to_ascii_lowercase()
}

/// Whether a file has this extension.
fn is_a(file: &Path, kind: &str) -> bool {
    file.extension().is_some_and(|e| e.eq_ignore_ascii_case(kind))
}

/// Whether a file name says that it is a DirectX normal map.
pub(super) fn directx(file: &Path) -> bool {
    let name = stem(file);
    let from = last(&name, NORMAL).unwrap_or(0);
    words(&name[from..]).any(|w| is(w, DIRECTX))
}

/// Runs of Latin letters in a file name, accented ones too. An accent may be a character of its own
/// (U+0300 to U+036F), as macOS likes to store it. The `µ` of a unit is no letter.
fn words(name: &str) -> impl Iterator<Item = &str> {
    name.split(|c: char| !c.is_alphabetic() && c < '\u{300}' || c == 'µ' || c > '\u{36f}')
}

/// Whether a word is on a list, alone or as in `heightmap` and `normaltexture`.
fn is(word: &str, list: &str) -> bool {
    let word = word.strip_suffix("map").or(word.strip_suffix("texture")).unwrap_or(word);
    list.split_whitespace().any(|w| w == word)
}

/// Where the last word that is on a list stands in a file name, from the `_` before it.
fn last(name: &str, list: &str) -> Option<usize> {
    let mut ends = name.rmatch_indices('_').map(|(at, _)| at);
    ends.find(|at| words(&name[at + 1..]).next().is_some_and(|w| is(w, list)))
}

/// Every file under a folder. Links to folders are not followed, and folders that cannot be read
/// are passed over.
fn walk(folder: &Path, files: &mut Vec<PathBuf>) {
    for entry in std::fs::read_dir(folder).into_iter().flatten().flatten() {
        let path = entry.path();
        if entry.file_type().is_ok_and(|t| t.is_dir()) {
            walk(&path, files);
        } else if path.is_file() {
            files.push(path);
        }
    }
}
