// SPDX-License-Identifier: MPL-2.0
//! `mapsynth distill`.
use super::batch::{Job, jobs};
use super::demo::SURFACES;
use super::*;
use std::io::Write;
use std::path::{Path, PathBuf};
use std::str::FromStr;

fn help() -> String {
    format!(
        "\
Distill height, normal and roughness maps into MapSynth `.mstat 1` profiles.

mapsynth distill --height FILE --license TAG [options]     one material (--normal works too)
mapsynth distill --batch FOLDER|MANIFEST.json [options]    many
mapsynth distill --self-demo [options]                     made-up surfaces, no files needed

In a FOLDER, each subfolder is one material, however deep its maps lie. Loose files are grouped by
name. If there is a manifest.json in it, only what that lists is measured.

  --height FILE        height map
  --normal FILE        normal map: OpenGL, or DirectX if its name says so (_nor_dx, _NormalDX)
  --rough FILE         linear roughness map, from 0 to 1
  --linearize-normal   the normal map is sRGB-encoded (in a batch: all of them)
  --name NAME          material name (default: sample)
  --size-m M           width of the patch in metres (default: 1); texels are square
  --height-scale-m M   metres to one unit of the height map (default: 1); pictures go from 0
                       (black) to 1 (white), so for them it is how deep the relief is
  --width N            width of RAW float32 files in texels
  --height-px N        height of RAW float32 files in texels
  --max-dim N          halve maps until no side is longer (default: 256, 0: never)
  --demo-size N        side of the --self-demo surfaces in texels (default: 96)
  --source TEXT        where the maps came from: a DOI, a dataset, a URL
  --license TAG        required for maps, one of:
                       {}
  --out PATH           a folder, or a `.mstat` file for one material
                       (default: standard output; for --batch the folder mstat_out)
  --format md|json     summary of --batch and --self-demo (default: md)
  --summary FILE       write that summary to a file as well
",
        LICENSES.join(", ")
    )
}

/// What to do, from the command line.
struct Options {
    demo: bool,
    demo_size: usize,
    batch: Option<PathBuf>,
    job: Job,
    out: Option<PathBuf>,
    json: bool,
    summary: Option<PathBuf>,
}

/// Run `mapsynth distill` with the arguments that follow it.
pub fn run(args: &[String]) -> Result<(), String> {
    if args.iter().any(|a| a == "-h" || a == "--help") {
        return print(&help());
    }
    let o = parse(args)?;
    let mut profiles = Vec::new();
    if o.demo {
        let source = or(&o.job.source, "synthetic-self-demo");
        let license = license(or(&o.job.license, "MPL-2.0"))?;
        for surface in &SURFACES {
            let (height, rough) = surface.maps(o.demo_size);
            let p = measure(surface.name, surface.size_m, Some(&height), None, Some(&rough))?;
            let p = Profile { source: source.into(), license: license.into(), ..p };
            if let Some(folder) = &o.out {
                save(folder, &p)?;
            }
            profiles.push(p);
        }
    } else if let Some(path) = &o.batch {
        let folder = o.out.as_deref().unwrap_or(Path::new("mstat_out"));
        for job in jobs(path, &o.job)? {
            let written = job.run().and_then(|p| save(folder, &p).map(|()| p));
            // If one fails, the warnings about those before it still count, and so does what was
            // wrong with its own maps before they were read.
            profiles.push(written.inspect_err(|_| {
                warn(&profiles);
                say(&job.name, &job.warnings);
            })?);
        }
    } else {
        let p = o.job.run()?;
        warn(std::slice::from_ref(&p));
        return match &o.out {
            None => print(&p.to_mstat()),
            Some(file) if file.extension().is_some_and(|e| e == "mstat") => {
                write(file, &p.to_mstat())
            }
            Some(folder) => save(folder, &p),
        };
    }

    warn(&profiles);
    let summary = if o.json { json(&profiles) } else { markdown(&profiles) };
    if let Some(file) = &o.summary {
        write(file, &summary)?;
    }
    print(&summary)
}

fn parse(args: &[String]) -> Result<Options, String> {
    let mut o = Options {
        demo: false,
        demo_size: 96,
        batch: None,
        job: Job::default(),
        out: None,
        json: false,
        summary: None,
    };
    let mut args = args.iter();
    while let Some(arg) = args.next() {
        // Both `--flag value` and `--flag=value`.
        let (flag, joined) = match arg.split_once('=') {
            Some((flag, value)) => (flag, Some(value)),
            None => (arg.as_str(), None),
        };
        let mut value = || {
            joined
                .or_else(|| args.next().map(String::as_str).filter(|v| !v.starts_with("--")))
                .ok_or_else(|| format!("{flag} needs a value"))
        };
        match flag {
            "--self-demo" if joined.is_none() => o.demo = true,
            "--linearize-normal" if joined.is_none() => o.job.linearize_normal = true,
            "--batch" => o.batch = Some(value()?.into()),
            "--height" => o.job.height = Some(value()?.into()),
            "--normal" => o.job.normal = Some(value()?.into()),
            "--rough" => o.job.rough = Some(value()?.into()),
            "--name" => o.job.name = value()?.into(),
            "--size-m" => o.job.size_m = number(flag, value()?)?,
            "--height-scale-m" => o.job.height_scale_m = number(flag, value()?)?,
            "--width" => o.job.raw_size.0 = Some(number(flag, value()?)?),
            "--height-px" => o.job.raw_size.1 = Some(number(flag, value()?)?),
            // Less than nothing also means never.
            "--max-dim" => o.job.max_dim = number::<i64>(flag, value()?)?.max(0) as usize,
            "--demo-size" => o.demo_size = number(flag, value()?)?,
            "--source" => o.job.source = value()?.into(),
            "--license" => o.job.license = value()?.into(),
            "--out" => o.out = Some(value()?.into()),
            "--format" => {
                o.json = match value()? {
                    "md" => false,
                    "json" => true,
                    other => return Err(format!("--format is md or json, not '{other}'")),
                }
            }
            "--summary" => o.summary = Some(value()?.into()),
            _ => return Err(format!("unknown argument '{arg}' (see mapsynth distill --help)")),
        }
    }
    if o.demo && o.batch.is_some() {
        return Err("--self-demo and --batch do not go together".into());
    }
    if !(1..=8192).contains(&o.demo_size) {
        return Err(format!("--demo-size {}: expected 1..=8192", o.demo_size));
    }
    if !o.demo && o.batch.is_none() {
        if o.job.height.is_none() && o.job.normal.is_none() {
            return Err("give --height and/or --normal, or use --self-demo or --batch".into());
        }
        if o.job.license.is_empty() {
            return Err("--license is required, so that a profile says how it may be used".into());
        }
    }
    Ok(o)
}

fn number<T: FromStr>(flag: &str, text: &str) -> Result<T, String> {
    text.trim().parse().map_err(|_| format!("{flag}: '{text}' is not a number it can take"))
}

fn or<'a>(text: &'a str, default: &'a str) -> &'a str {
    if text.is_empty() { default } else { text }
}

/// Say what looks wrong with the maps, and what their licenses do not allow.
fn warn(profiles: &[Profile]) {
    for p in profiles {
        say(&p.name, &p.warnings);
    }
    if profiles.iter().any(|p| p.license == ACADEMIC) {
        eprintln!(
            "WARNING: license '{ACADEMIC}': emitting .mstat statistics only; \
             do NOT copy, commit, or ship raw scan images."
        );
    }
}

/// Say what looks wrong with the maps of one material.
fn say(name: &str, warnings: &[String]) {
    for text in warnings {
        eprintln!("WARNING: {name}: {text}");
    }
}

fn save(folder: &Path, p: &Profile) -> Result<(), String> {
    write(&folder.join(format!("{}.mstat", p.name)), &p.to_mstat())
}

/// Write a file, and the folders on the way to it.
fn write(path: &Path, text: &str) -> Result<(), String> {
    path.parent()
        .map_or(Ok(()), std::fs::create_dir_all)
        .and_then(|()| std::fs::write(path, text))
        .map_err(|e| format!("{}: {e}", path.display()))
}

fn print(text: &str) -> Result<(), String> {
    let mut out = std::io::stdout().lock();
    out.write_all(text.as_bytes())
        .and_then(|()| out.flush())
        .map_err(|e| format!("standard output: {e}"))
}

/// Profiles as a Markdown table.
fn markdown(profiles: &[Profile]) -> String {
    let mut out = "| Name | Size (m) | Slope Mean | Slope Std | Skew | Kurtosis | Rough Mean \
                   | Euler@0.50 | License |\n\
                   | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |\n"
        .to_string();
    for p in profiles {
        out += &format!(
            "| `{}` | {} | {:.4} | {:.4} | {:.3} | {:.3} | {:.3} | {:+.2} | `{}` |\n",
            p.name,
            if p.size_m < 1e-4 { metres(p.size_m) } else { format!("{:.4}", p.size_m) },
            p.slope_mean,
            p.slope_std,
            p.slope_skew,
            p.slope_kurtosis,
            p.rough_mean,
            p.minkowski[2].euler,
            p.license
        );
    }
    out
}

/// Profiles as a JSON list.
fn json(profiles: &[Profile]) -> String {
    let object = |p: &Profile| {
        let fields = [
            ("name", quoted(&p.name)),
            ("size_m", if p.size_m < 1e-4 { metres(p.size_m) } else { rounded(p.size_m) }),
            ("slope_mean", rounded(p.slope_mean)),
            ("slope_std", rounded(p.slope_std)),
            ("slope_skew", rounded(p.slope_skew)),
            ("slope_kurtosis", rounded(p.slope_kurtosis)),
            ("rough_mean", rounded(p.rough_mean)),
            ("rough_std", rounded(p.rough_std)),
            ("euler_mid", rounded(p.minkowski[2].euler)),
            ("source", quoted(&p.source)),
            ("license", quoted(&p.license)),
        ];
        let lines = fields.map(|(key, value)| format!("    \"{key}\": {value}"));
        format!("  {{\n{}\n  }}", lines.join(",\n"))
    };
    let objects: Vec<String> = profiles.iter().map(object).collect();
    format!("[\n{}\n]\n", objects.join(",\n"))
}

/// Text as JSON, in plain ASCII.
fn quoted(text: &str) -> String {
    let mut out = String::from("\"");
    for c in text.chars() {
        match c {
            '"' => out += "\\\"",
            '\\' => out += "\\\\",
            '\n' => out += "\\n",
            '\r' => out += "\\r",
            '\t' => out += "\\t",
            ' '..='~' => out.push(c),
            _ => {
                for unit in c.encode_utf16(&mut [0; 2]) {
                    out += &format!("\\u{unit:04x}");
                }
            }
        }
    }
    out + "\""
}

/// A number as JSON, to six decimals and no longer than it has to be.
fn rounded(v: f64) -> String {
    format!("{:?}", fixed(v).parse::<f64>().unwrap_or(0.0))
}
