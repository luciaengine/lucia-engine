// SPDX-License-Identifier: MPL-2.0
//! Reads scanned maps from PGM, PPM, PFM, RAW `f32`, CSV, PNG and JPEG files. TIFF, BMP and WebP
//! need the `scans` feature.
use super::*;
use std::path::Path;

/// Width and height in texels of RAW files, which do not say it themselves.
pub type RawSize = (Option<i64>, Option<i64>);

/// A normal map, and what was noticed while reading it.
#[derive(Debug, Clone, PartialEq)]
pub struct Normals {
    /// Unit vectors, y up.
    pub map: Grid<[f64; 3]>,
    /// How it was decoded, if not as it stands.
    pub notes: Vec<String>,
    /// What looks wrong with it.
    pub warning: Option<String>,
}

/// Texels of one channel or of three.
enum Texels<C> {
    Grey(Grid<f64>),
    Colour(Grid<[C; 3]>),
}

impl<C> Texels<C> {
    fn colour(self) -> Result<Grid<[C; 3]>, String> {
        match self {
            Texels::Colour(g) => Ok(g),
            Texels::Grey(_) => Err("a normal map needs 3 channels, this has 1".into()),
        }
    }
}

/// Read a height map, and hand it over with what looks wrong with it. Colours become grey.
pub fn heights(path: &Path, size: RawSize) -> Result<(Grid<f64>, Option<String>), String> {
    let (map, coloured) = open(path, |kind, data| grey(kind, data, size, true))?;
    let warning = coloured.then(|| {
        format!("height_map_in_colours ({}): brightness is taken for height", file_name(path))
    });
    Ok((map, warning))
}

/// Read a roughness map: 0 to 1, with NaN or infinity for gaps.
pub fn roughness(path: &Path, size: RawSize) -> Result<Grid<f64>, String> {
    open(path, |kind, data| match grey(kind, data, size, false)? {
        (map, false) => super::roughness(map),
        _ => Err("a roughness map is grey, not in colours. If this holds several maps, save the \
                  channel with the roughness alone (in _arm the green one)"
            .into()),
    })
}

/// A map of one number a texel, and whether they come from colours. In a PFM these can be `heights`
/// of any size.
fn grey(
    kind: &str,
    data: &[u8],
    size: RawSize,
    heights: bool,
) -> Result<(Grid<f64>, bool), String> {
    Ok(match kind {
        "pgm" | "ppm" | "pfm" | "pnm" => match netpbm(data)? {
            Texels::Grey(g) => (g, false),
            Texels::Colour(g) => {
                let white = match heights && data.starts_with(b"PF") {
                    true => known(&g).flatten().fold(0.0, |most, v| v.abs().max(most)),
                    false => 1.0,
                };
                let coloured = coloured(&g, white);
                (g.map(|[r, g, b]| 0.2126 * r + 0.7152 * g + 0.0722 * b), coloured)
            }
        },
        "raw" | "f32" | "bin" => (raw(data, size)?.map(|[v]| v), false),
        "csv" => (csv(data)?, false),
        _ => match picture(data)? {
            Texels::Grey(g) => (g, false),
            Texels::Colour(g) => {
                let coloured = coloured(&g, 255.0);
                // Rec. 601 luma in 16.16 fixed point, as image libraries round it.
                let luma = |c: [u8; 3]| {
                    let [r, g, b] = c.map(u32::from);
                    f64::from((r * 19595 + g * 38470 + b * 7471 + 0x8000) >> 16) / 255.0
                };
                (g.map(luma), coloured)
            }
        },
    })
}

/// Whether the channels are more than a tenth of white apart on average, gaps left out. Grey stored
/// as colours has them at the same value, but for a trace that a JPEG leaves.
fn coloured<C: Copy + Into<f64>>(g: &Grid<[C; 3]>, white: f64) -> bool {
    let apart = |c: &[C; 3]| {
        let c: [f64; 3] = c.map(Into::into);
        let [r, g, b] = c;
        // `max` and `min` would pass over NaN.
        c.iter().all(|v| v.is_finite()).then(|| r.max(g).max(b) - r.min(g).min(b))
    };
    let known = || g.d.iter().filter_map(apart);
    sum(known()) > 0.1 * white * known().count() as f64
}

/// The name of a file, for messages.
pub(super) fn file_name(path: &Path) -> std::borrow::Cow<'_, str> {
    path.file_name().unwrap_or_default().to_string_lossy()
}

/// Read a normal map: OpenGL, or DirectX if its name says so, whose y is turned round. It holds
/// vectors (-1 to 1) if anything in it is negative, else colours (0 to 1), which `linearize` takes
/// out of sRGB first.
pub fn normals(path: &Path, size: RawSize, linearize: bool) -> Result<Normals, String> {
    let (texels, signed) = open(path, |kind, data| {
        let texels = match kind {
            "pgm" | "ppm" | "pfm" | "pnm" => netpbm(data)?.colour()?,
            "raw" | "f32" | "bin" => raw(data, size)?,
            "csv" => return Err("normals cannot be read from a CSV".into()),
            _ => picture(data)?.colour()?.map(|c| c.map(|v| f64::from(v) / 255.0)),
        };
        let signed = known(&texels).flatten().any(|v| *v < -1e-4);
        let above = known(&texels).filter(|c| c.iter().any(|v| *v > 2.0)).count();
        if !signed && 2 * above > known(&texels).count() {
            return Err("the colours of a normal map go from 0 to 1, but most of this one is \
                        above 2: divide it by 255 or 65535"
                .into());
        }
        Ok((texels, signed))
    })?;

    let directx = batch::directx(path);
    // Little green: a finished sRGB picture was turned round. That has to be undone before it is
    // decoded. To a linear one it makes no difference.
    let early = directx && !signed && mean(&texels, 1) < 0.5;
    let texels = if early { texels.map(|[r, g, b]| [r, 1.0 - g, b]) } else { texels };

    let (mut notes, mut warning) = (Vec::new(), None);
    if linearize && !signed {
        notes.push("normal map sRGB->linear applied (--linearize-normal)".into());
    }
    if !signed && let Some(why) = misread(&texels, linearize) {
        let (likely, how) = if linearize { ("linear", "without") } else { ("srgb", "with") };
        warning = Some(format!(
            "normal_map_likely_{likely} ({}): {why}; read it {how} --linearize-normal, which in a \
             batch counts for all, or with \"linearize_normal\": {} in a manifest",
            file_name(path),
            !linearize
        ));
    }
    if directx {
        notes.push("DirectX normal map, y turned round".into());
    }

    let map = texels.map(|c| {
        // A gap has no direction, whatever its other channels say.
        if !c.iter().all(|v| v.is_finite()) {
            return UP;
        }
        let [x, y, z] = match (signed, linearize) {
            (true, _) => c,
            (false, true) => c.map(|v| linear(v) * 2.0 - 1.0),
            (false, false) => c.map(|v| v * 2.0 - 1.0),
        };
        let y = if directx && !early { -y } else { y };
        unit([x, y, z.max(1e-4)])
    });
    Ok(Normals { map, notes, warning })
}

/// The texels without NaN and infinity.
fn known(g: &Grid<[f64; 3]>) -> impl Iterator<Item = &[f64; 3]> {
    g.d.iter().filter(|c| c.iter().all(|v| v.is_finite()))
}

/// The mean of one channel of those.
fn mean(g: &Grid<[f64; 3]>, channel: usize) -> f64 {
    known(g).fold(0.0, |s, c| s + c[channel]) / known(g).count() as f64
}

/// sRGB to linear (IEC 61966-2-1).
fn linear(c: f64) -> f64 {
    let c = c.clamp(0.0, 1.0);
    if c <= 0.04045 { c / 12.92 } else { ((c + 0.055) / 1.055).powf(2.4) }
}

/// Whether colours make better normals the other way, taken out of sRGB or not: closer to length 1
/// and less than half as tilted on the whole. If so, the numbers that say so.
fn misread(colours: &Grid<[f64; 3]>, linearize: bool) -> Option<String> {
    let (red, green) = (mean(colours, 0), mean(colours, 1));
    if !linearize && red.min(green) <= 0.62 {
        return None;
    }
    // Mean x, mean y and mean error in length of the normals.
    let look = |decode: fn(f64) -> f64| {
        let mut s = [0.0; 3];
        for c in known(colours) {
            let [x, y, z] = c.map(|v| decode(v) * 2.0 - 1.0);
            s[0] += x;
            s[1] += y;
            s[2] += ((x * x + y * y + z * z).sqrt() - 1.0).abs();
        }
        s.map(|v| v / known(colours).count() as f64)
    };
    let (raw, lin) = (look(|v| v), look(linear));
    let tilt = |s: [f64; 3]| s[0].abs() + s[1].abs();
    let (this, other) = if linearize { (lin, raw) } else { (raw, lin) };
    let better = tilt(other) < tilt(this) * 0.5 && other[2] < this[2];
    better.then(|| {
        format!(
            "mean_rgb=({red:.3},{green:.3}) raw_xy=({:+.3},{:+.3}) raw_len_dev={:.3} -> \
             linear_xy=({:+.3},{:+.3}) linear_len_dev={:.3}",
            raw[0], raw[1], raw[2], lin[0], lin[1], lin[2]
        )
    })
}

/// Read a file and hand it over with its extension in lower case. Errors name the file.
fn open<T>(
    path: &Path,
    decode: impl FnOnce(&str, &[u8]) -> Result<T, String>,
) -> Result<T, String> {
    let kind = path.extension().unwrap_or_default().to_string_lossy().to_ascii_lowercase();
    std::fs::read(path)
        .map_err(|e| e.to_string())
        .and_then(|data| decode(&kind, &data))
        .map_err(|e| format!("{}: {e}", path.display()))
}

/// PGM, PPM (text or binary, up to 16 bits) and PFM.
fn netpbm(data: &[u8]) -> Result<Texels<f64>, String> {
    let bad = || "broken PGM, PPM or PFM header".to_string();
    let mut rest = data;
    let magic = word(&mut rest).ok_or_else(bad)?;
    let channels = match magic {
        "P2" | "P5" | "Pf" => 1,
        "P3" | "P6" | "PF" => 3,
        _ => return Err("not a PGM, PPM or PFM file".into()),
    };
    let mut side = || word(&mut rest)?.parse().ok().filter(|n: &usize| *n > 0);
    let (w, h) = side().zip(side()).ok_or_else(bad)?;
    // The largest value, or for a PFM the scale.
    let top = word(&mut rest).ok_or_else(bad)?;
    if let [9..=13 | b' ', body @ ..] = rest {
        rest = body;
    }

    let count = [h, channels].into_iter().try_fold(w, usize::checked_mul);
    let values: Vec<f64> = if matches!(magic, "Pf" | "PF") {
        let scale: f64 = top.parse().ok().filter(|s| *s != 0.0).ok_or_else(bad)?;
        let read = if scale < 0.0 { f32::from_le_bytes } else { f32::from_be_bytes };
        let v: Vec<f64> =
            items(rest, count)?.iter().map(|b| f64::from(read(*b)) * scale.abs()).collect();
        // The bottom row comes first.
        v.chunks(w * channels).rev().flatten().copied().collect()
    } else {
        let top: u16 = top.parse().ok().filter(|n| *n > 0).ok_or_else(bad)?;
        let scale = 1.0 / f64::from(top);
        if matches!(magic, "P2" | "P3") {
            (0..count.ok_or_else(short)?)
                .map(|_| {
                    let v = word(&mut rest).ok_or_else(short)?;
                    let v: i64 = v.parse().map_err(|_| format!("'{v}' is not a whole number"))?;
                    Ok(v as f64 * scale)
                })
                .collect::<Result<_, String>>()?
        } else if top < 256 {
            items(rest, count)?.iter().map(|[b]| f64::from(*b) * scale).collect()
        } else {
            items(rest, count)?.iter().map(|b| f64::from(u16::from_be_bytes(*b)) * scale).collect()
        }
    };
    Ok(match channels {
        1 => Texels::Grey(Grid { w, h, d: values }),
        _ => Texels::Colour(Grid { w, h, d: values.as_chunks().0.to_vec() }),
    })
}

/// The next word of a Netpbm file, past blanks and `#` comments.
fn word<'a>(rest: &mut &'a [u8]) -> Option<&'a str> {
    let blank = |c: &u8| matches!(c, 9..=13 | b' ');
    loop {
        match rest.first()? {
            b'#' => *rest = &rest[rest.iter().position(|c| *c == b'\n').unwrap_or(rest.len())..],
            c if blank(c) => *rest = &rest[1..],
            _ => break,
        }
    }
    let end = rest.iter().position(|c| blank(c) || *c == b'#').unwrap_or(rest.len());
    let (word, tail) = rest.split_at(end);
    *rest = tail;
    std::str::from_utf8(word).ok()
}

/// The first `count` items of `N` bytes each. What comes after them is ignored.
fn items<const N: usize>(data: &[u8], count: Option<usize>) -> Result<&[[u8; N]], String> {
    count.and_then(|n| data.as_chunks().0.get(..n)).ok_or_else(short)
}

fn short() -> String {
    "the file ends before its last texel".into()
}

/// Little-endian `f32`, `N` to a texel, without a header.
fn raw<const N: usize>(data: &[u8], (w, h): RawSize) -> Result<Grid<[f64; N]>, String> {
    let side = |n: Option<i64>| n.and_then(|n| usize::try_from(n).ok()).filter(|n| *n > 0);
    let (w, h) =
        side(w).zip(side(h)).ok_or("RAW float32 needs a positive --width and --height-px")?;
    // Its length is all that such a file says about itself.
    let bytes = [h, N, 4].iter().fold(w as u128, |bytes, n| bytes.saturating_mul(*n as u128));
    if data.len() as u128 != bytes {
        return Err(format!(
            "{w}x{h}x{N} float32 take {bytes} bytes, this has {}: another size or type, a header, \
             or several slices?",
            data.len()
        ));
    }
    let values = data.as_chunks().0.iter().map(|b| f64::from(f32::from_le_bytes(*b)));
    Ok(Grid { w, h, d: values.collect::<Vec<_>>().as_chunks().0.to_vec() })
}

/// A table of heights or roughness, one row to a line. Between two numbers, cells that are empty or
/// start with `#`, as `#N/A` does, are gaps. At the ends of a line they do not count. Between two
/// rows, a line of them is a row of gaps.
fn csv(data: &[u8]) -> Result<Grid<f64>, String> {
    let text = std::str::from_utf8(data).map_err(|e| e.to_string())?;
    // Spreadsheets like to start with a byte order mark.
    let text = text.strip_prefix('\u{feff}').unwrap_or(text);
    let (mut w, mut d, mut end, mut holes) = (0, Vec::<f64>::new(), 0, 0);
    for line in text.split(['\n', '\r']) {
        let start = d.len();
        let mut empty = 0;
        for cell in line.split(',') {
            let cell = cell.trim();
            // Both quotes or none: a cell like "0,5" is one number, and not one that can be read.
            let bare = cell.strip_prefix('"').and_then(|c| c.strip_suffix('"'));
            let cell = bare.unwrap_or(cell).trim();
            if cell.is_empty() || cell.starts_with('#') {
                empty += 1;
                continue;
            }
            if d.len() > start {
                d.resize(d.len() + empty, f64::NAN);
                if w == 0 {
                    holes += empty;
                }
            }
            empty = 0;
            d.push(cell.parse().map_err(|_| format!("'{cell:.40}' is not a number"))?);
        }
        let found = d.len() - start;
        if found == 0 {
            // Not all of these are rows of gaps: some are blank, others are comments that a
            // spreadsheet filled up with commas. `#N/A` and its like have neither blanks nor small
            // letters.
            let mut cells = line.split(',').map(|cell| cell.trim_matches([' ', '\t', '"']));
            let first = cells.next().unwrap_or_default();
            let words = |c: char| c == ' ' || c.is_alphabetic() && !c.is_uppercase();
            let note = first.contains(words) && cells.all(str::is_empty);
            if empty >= w.max(2) && !note {
                d.resize(start + w, f64::NAN);
            }
            continue;
        }
        if w == 0 {
            w = found;
        } else if found != w {
            return Err(format!(
                "row {} spans {found} cells from its first number to its last, the first row {w}: \
                 leave out the numbers of columns and rows, or write nan for gaps at the ends of a \
                 line",
                start / w + 1
            ));
        }
        end = d.len();
    }
    if w == 0 {
        return Err("no numbers in the file".into());
    }
    d.truncate(end);
    let h = end / w;

    // What else such a file can hold passes for a map too, and gives numbers that look sound.
    let (few, many) = (w.min(h), w.max(h));
    if h > 1 && few < 12 && many > 8 * few {
        return Err(format!(
            "a table of {w}x{h} looks like a list of points, not like a map: a row of the map, or \
             a whole profile, belongs in one line. A map that narrow can be read as PFM"
        ));
    }
    // Numbers of columns may stand above every few of them only. Where a map has gaps in its first
    // row, some of the numbers there are neighbours, and most of the gaps go on in the next row.
    let alone = d[..w].windows(2).all(|two| two.iter().any(|v| v.is_nan()));
    let next = d.chunks(w).skip(1).find(|row| row.iter().any(|v| v.is_finite()));
    let below = d.iter().zip(next.unwrap_or_default());
    let bare = below.filter(|(v, next)| v.is_nan() && next.is_finite()).count();
    if h > 1 && 3 * holes > w && (alone || 3 * bare > w) {
        return Err("the first row has numbers above some columns only: leave out the numbers of \
                    columns, or write nan for gaps"
            .into());
    }
    // The numbers or positions of columns and rows run in equal steps, but for some rounding. The
    // first may be that of the corner. Heights can do so as well, but then those next to them go on
    // in much the same steps. Gaps do not count, unless they are about half of the line.
    let step = |from: usize, by: usize, n: usize, off: f64| {
        let line = || (1..n).map(|i| (i as f64, d[from + i * by])).filter(|(_, v)| v.is_finite());
        let ((i, a), (j, b)) = line().next().zip(line().next_back())?;
        let step = (b - a) / (j - i);
        let even = line().all(|(k, v)| ((v - a) / step - (k - i)).abs() < off);
        (even && 2 * line().count() > n).then_some(step)
    };
    for (line, n, by, next) in [("row", w, 1, w), ("column", h, w, 1)] {
        if n < 8 || n == d.len() {
            continue;
        }
        let Some(first) = step(0, by, n, 0.3) else { continue };
        // Up to a whole step off and three times as steep, but for some rounding.
        if !step(next, by, n, 1.01).is_some_and(|step| (0.33..3.01).contains(&(step / first))) {
            return Err(format!(
                "the first {line} runs in equal steps, unlike the next: leave out the numbers of \
                 columns and rows, or save the map as PFM if these are heights"
            ));
        }
    }
    Ok(Grid { w, h, d })
}

/// Any picture, told by what is in it, not by its name. Colours keep 8 bits a channel; one channel
/// keeps all it has.
fn picture(data: &[u8]) -> Result<Texels<u8>, String> {
    use image::{DynamicImage::*, ImageFormat};
    let format = match data {
        // BigTIFF, which `image` does not know.
        [b'I', b'I', b'+', 0, ..] | [b'M', b'M', 0, b'+', ..] => ImageFormat::Tiff,
        _ => image::guess_format(data).map_err(|e| e.to_string())?,
    };
    // Not `format.reading_enabled()`: any other crate in a program can turn on more of `image`.
    match format {
        ImageFormat::Png | ImageFormat::Jpeg => {}
        #[cfg(feature = "scans")]
        ImageFormat::Bmp | ImageFormat::WebP => {}
        #[cfg(feature = "scans")]
        ImageFormat::Tiff => return tiff(data),
        #[cfg(not(feature = "scans"))]
        ImageFormat::Bmp | ImageFormat::WebP | ImageFormat::Tiff => {
            return Err(format!("reading {format:?} needs a build with --features scans"));
        }
        _ => return Err(format!("{format:?} pictures cannot be read")),
    }
    if format == ImageFormat::Jpeg && !ends(data) {
        return Err(short());
    }
    let img = image::load_from_memory_with_format(data, format).map_err(|e| e.to_string())?;
    let (w, h) = (img.width() as usize, img.height() as usize);
    Ok(match img {
        ImageLuma8(_) | ImageLumaA8(_) => {
            let d = img.into_luma8().iter().map(|v| f64::from(*v) / 255.0).collect();
            Texels::Grey(Grid { w, h, d })
        }
        ImageLuma16(_) | ImageLumaA16(_) => {
            let d = img.into_luma16().iter().map(|v| f64::from(*v)).collect();
            Texels::Grey(whole(Grid { w, h, d })?)
        }
        ImageRgb16(_) | ImageRgba16(_) => {
            let d = img.to_rgb16().pixels().map(|p| p.0.map(|v| (v >> 8) as u8)).collect();
            Texels::Colour(Grid { w, h, d })
        }
        _ => Texels::Colour(Grid { w, h, d: img.to_rgb8().pixels().map(|p| p.0).collect() }),
    })
}

/// Whether a JPEG has its end marker. The decoder does not mind if it has not, and paints grey what
/// is missing from a file that was cut short.
fn ends(mut jpeg: &[u8]) -> bool {
    loop {
        jpeg = match jpeg {
            [0xff, 0xda, scan @ ..] => return scan.windows(2).any(|w| w == [0xff, 0xd9]),
            // Step over the segments of the header: a thumbnail in there has an end marker too.
            [0xff, 0xc0..=0xcf | 0xdb..=0xfe, a, b, ..] => {
                jpeg.get(2 + usize::from(u16::from_be_bytes([*a, *b]))..).unwrap_or_default()
            }
            [_, rest @ ..] => rest,
            [] => return false,
        }
    }
}

/// Whole numbers of 16 or 32 bits, scaled so that 65535 is white, however dark the map is. Beyond
/// that, on either side of 0, nobody can tell which number stands for white.
fn whole(g: Grid<f64>) -> Result<Grid<f64>, String> {
    if let Some(v) = g.d.iter().find(|v| v.abs() > 65535.0) {
        return Err(format!(
            "{v} does not fit in 16 bits: scale the map down, or save it as floats with gaps as NaN"
        ));
    }
    Ok(g.map(|v| v / 65535.0))
}

/// TIFF, by its own decoder: [`image`] knows no single channel of floats or signed numbers, and
/// scanned heights are often just that. Floats are taken as they are.
#[cfg(feature = "scans")]
fn tiff(data: &[u8]) -> Result<Texels<u8>, String> {
    use ::tiff::ColorType::{Gray, Multiband, RGB, RGBA};
    use ::tiff::decoder::{Decoder, DecodingResult as D, Limits};
    use ::tiff::tags::Tag;

    /// The first `N` channels of each texel, stored side by side or in one plane after another.
    fn first<T: Copy, const N: usize>(v: &[T], w: usize, h: usize, planar: bool) -> Grid<[T; N]> {
        let (texel, channel) = if planar { (1, w * h) } else { (v.len() / (w * h), 1) };
        let at = |i: usize| std::array::from_fn(|c| v[i * texel + c * channel]);
        Grid { w, h, d: (0..w * h).map(at).collect() }
    }

    // As much as `image` allows the other formats.
    const LARGEST: usize = 512 << 20;

    let text = |e: ::tiff::TiffError| e.to_string();
    let mut limits = Limits::default();
    limits.decoding_buffer_size = LARGEST;
    limits.intermediate_buffer_size = LARGEST;
    let mut file = Decoder::new(std::io::Cursor::new(data)).map_err(text)?.with_limits(limits);
    let (w, h) = file.dimensions().map_err(text)?;
    let (w, h) = (w as usize, h as usize);
    let kind = file.colortype().map_err(text)?;
    // Colours may be stored multiplied by their alpha, the channel after them.
    let extras = file.find_tag_unsigned_vec::<u16>(Tag::ExtraSamples).map_err(text)?;
    let faded = extras.is_some_and(|kinds| kinds.first() == Some(&1));

    // What the decoder passes over, gets wrong or panics at.
    let mut tag = |t, or: u32| file.find_tag_unsigned(t).map(|v| v.unwrap_or(or)).map_err(text);
    let (channels, tile) = (tag(Tag::SamplesPerPixel, 1)?, tag(Tag::TileLength, 0)?);
    let planar = channels > 1 && tag(Tag::PlanarConfiguration, 1)? == 2;
    let extra = !planar && channels > kind.num_samples().into();
    let inverse = tag(Tag::PhotometricInterpretation, 1)? == 0;
    let (packing, predicted) = (tag(Tag::Compression, 1)?, tag(Tag::Predictor, 1)? > 1);
    for (odd, how) in [
        (
            // Unpacked, PackBits and JPEG. Pillow leaves the tag there when it is handed the tags
            // of another file. Other programs pass over it, the decoder would obey it.
            predicted && matches!(packing, 1 | 7 | 32773),
            "with a predictor that its packing does not have: save it without that tag",
        ),
        (
            // They would come out as 1 - v, which leaves little of small ones.
            kind == Gray(32) && inverse && tag(Tag::SampleFormat, 1)? == 3,
            "as floats with white as zero: save it with black as zero",
        ),
        ((2..=8).contains(&tag(Tag::Orientation, 1)?), "mirrored or turned: save it upright"),
        (tag(Tag::FillOrder, 1)? == 2, "with the bits of each byte in reverse: save it anew"),
        (
            planar && tile > 0 && !(h as u32).is_multiple_of(tile),
            "in tiles of one channel each: save it in strips",
        ),
        (
            extra && (tile > 0 || predicted),
            "with extra channels in tiles or with a predictor: save it without them",
        ),
        (
            faded && matches!(kind, Multiband { .. }),
            "as grey multiplied by alpha: save it without alpha",
        ),
    ] {
        if odd {
            return Err(format!("the TIFF is stored {how}"));
        }
    }

    // A JPEG in here would be read as whole, too, if it is cut short: see `ends`.
    if packing == 7 {
        let (at, size) = match tile {
            0 => (Tag::StripOffsets, Tag::StripByteCounts),
            _ => (Tag::TileOffsets, Tag::TileByteCounts),
        };
        let mut list = |t| file.find_tag_unsigned_vec::<u64>(t).map_err(text);
        let mut parts = list(at)?.into_iter().flatten().zip(list(size)?.into_iter().flatten());
        if parts.any(|(at, size)| at.saturating_add(size) > data.len() as u64) {
            return Err(short());
        }
    }

    // Of planes that do not all fit, it would read the first and say nothing.
    if file.image_buffer_layout().map_err(text)?.complete_len > LARGEST {
        return Err("the TIFF is too large".into());
    }
    let mut v = D::U8(Vec::new());
    file.read_image_to_buffer(&mut v).map_err(|e| match text(e) {
        // It says so of sound files too, if a tile ends in one flat colour.
        e if tile > 0 && e.contains("no lzw end code") => format!("{e}: save it in strips"),
        e => e,
    })?;
    let colour = |v: &[u8]| match faded {
        false => first(v, w, h, planar),
        true => first(v, w, h, planar).map(|[r, g, b, a]| {
            let a = u32::from(a);
            [r, g, b].map(|c| (u32::from(c) * 255).checked_div(a).unwrap_or(0).min(255) as u8)
        }),
    };
    Ok(match (kind, v) {
        (RGB(8) | RGBA(8), D::U8(v)) => Texels::Colour(colour(&v)),
        (RGB(16) | RGBA(16), D::U16(v)) => {
            let v: Vec<u8> = v.iter().map(|v| (v >> 8) as u8).collect();
            Texels::Colour(colour(&v))
        }
        // Grey with alpha comes as two bands.
        (Gray(8) | Multiband { bit_depth: 8, .. }, D::U8(v)) => {
            Texels::Grey(first(&v, w, h, planar).map(|[v]| f64::from(v) / 255.0))
        }
        (Gray(16) | Multiband { bit_depth: 16, .. }, D::U16(v)) => {
            Texels::Grey(whole(first(&v, w, h, planar).map(|[v]| f64::from(v)))?)
        }
        (Gray(16), D::I16(v)) => Texels::Grey(whole(first(&v, w, h, planar).map(|[v]| v.into()))?),
        (Gray(32), D::U32(v)) => Texels::Grey(whole(first(&v, w, h, planar).map(|[v]| v.into()))?),
        (Gray(32), D::I32(v)) => Texels::Grey(whole(first(&v, w, h, planar).map(|[v]| v.into()))?),
        (Gray(32), D::F32(v)) => Texels::Grey(first(&v, w, h, planar).map(|[v]| v.into())),
        _ => {
            return Err(format!(
                "{kind:?} TIFF cannot be read: save it as unsigned 8 or 16-bit grey or RGB without \
                 JPEG, or as 32-bit floats"
            ));
        }
    })
}
