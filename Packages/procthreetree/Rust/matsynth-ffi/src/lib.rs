// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Panic-safe C ABI wrapper around xirtus/Matsynth (MPL-2.0).

mod snow_tile;

use std::cell::RefCell;
use std::ffi::{CStr, CString, c_char};
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::ptr;
use std::sync::OnceLock;

use matsynth::events::{Event, Rect, Surface};
use matsynth::ground::Top;
use matsynth::material::{Material, to_srgb};
use matsynth::preset::Engine;

thread_local! {
    static LAST_ERROR: RefCell<CString> = RefCell::new(CString::new("").unwrap());
}

fn set_last_error(msg: impl Into<String>) {
    let mut s = msg.into();
    s.retain(|c| c != '\0');
    let cs = CString::new(s).unwrap_or_else(|_| CString::new("matsynth error").unwrap());
    LAST_ERROR.with(|cell| {
        *cell.borrow_mut() = cs;
    });
}

fn clear_last_error() {
    set_last_error("");
}

fn panic_message(payload: Box<dyn std::any::Any + Send>) -> String {
    if let Some(s) = payload.downcast_ref::<&str>() {
        (*s).to_string()
    } else if let Some(s) = payload.downcast_ref::<String>() {
        s.clone()
    } else {
        "unknown Rust panic in matsynth-ffi".to_string()
    }
}

struct PresetEntry {
    name: CString,
    display_name: CString,
    category: CString,
    description: CString,
    is_core: bool,
}

fn title_case_slug(slug: &str) -> String {
    let mut out = String::with_capacity(slug.len());
    for (i, part) in slug.split('_').filter(|p| !p.is_empty()).enumerate() {
        if i > 0 {
            out.push(' ');
        }
        let mut chars = part.chars();
        if let Some(first) = chars.next() {
            for up in first.to_uppercase() {
                out.push(up);
            }
            out.push_str(chars.as_str());
        }
    }
    out
}

fn build_preset_catalog() -> Vec<PresetEntry> {
    let mut entries = Vec::with_capacity(4 + 120 + snow_tile::PRESETS.len());
    let core: [(&str, &str, &str); 4] = [
        ("forest_floor", "Forest Floor (Core)", "Calibrated procedural forest floor with litter, soil, and twigs."),
        ("bark", "Bark (Core)", "Calibrated procedural tree bark grown by trunk expansion."),
        ("rock_face", "Rock Face (Core)", "Calibrated procedural fractured and weathered rock face."),
        ("mud_leaves", "Mud & Leaves (Core)", "Calibrated procedural damp soil covered in fallen leaves."),
    ];
    for (name, display, desc) in core {
        entries.push(PresetEntry {
            name: CString::new(name).unwrap(),
            display_name: CString::new(display).unwrap(),
            category: CString::new("core").unwrap(),
            description: CString::new(desc).unwrap(),
            is_core: true,
        });
    }

    for preset in matsynth::presets::all() {
        let category = match preset.engine {
            Engine::Bark(_) => "bark",
            Engine::Ground(_) => "ground",
            Engine::Rock(_) => "rock",
            Engine::Masonry(_) => "masonry",
        };
        let display = title_case_slug(&preset.name);
        let desc = format!("Procedural {category} PBR material preset ({}).", preset.name);
        let (Ok(name), Ok(display_name), Ok(cat), Ok(description)) = (
            CString::new(preset.name),
            CString::new(display),
            CString::new(category),
            CString::new(desc),
        ) else {
            continue;
        };
        entries.push(PresetEntry {
            name,
            display_name,
            category: cat,
            description,
            is_core: false,
        });
    }
    for (name, _) in snow_tile::PRESETS {
        entries.push(PresetEntry {
            name: CString::new(name).unwrap(),
            display_name: CString::new(title_case_slug(name)).unwrap(),
            category: CString::new("snow").unwrap(),
            description: CString::new("Tileable snow or ice with grain and roughness filtered at bake resolution.").unwrap(),
            is_core: false,
        });
    }
    entries
}

fn catalog() -> &'static [PresetEntry] {
    static CATALOG: OnceLock<Vec<PresetEntry>> = OnceLock::new();
    CATALOG.get_or_init(build_preset_catalog).as_slice()
}

#[repr(C)]
pub struct MatsynthPresetMeta {
    pub name: *const c_char,
    pub display_name: *const c_char,
    pub category: *const c_char,
    pub description: *const c_char,
    pub is_core: u8,
}

#[repr(C)]
pub struct MatsynthMaterialOut {
    pub width: u32,
    pub height: u32,
    pub albedo_rgba8: *mut u8,
    pub normal_rgba8: *mut u8,
    pub orm_rgba8: *mut u8,
    pub height_u16: *mut u16,
    pub min_height_m: f32,
    pub max_height_m: f32,
}

impl MatsynthMaterialOut {
    fn empty() -> Self {
        Self {
            width: 0,
            height: 0,
            albedo_rgba8: ptr::null_mut(),
            normal_rgba8: ptr::null_mut(),
            orm_rgba8: ptr::null_mut(),
            height_u16: ptr::null_mut(),
            min_height_m: 0.0,
            max_height_m: 0.0,
        }
    }
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct MatsynthDirtyRect {
    pub x: u32,
    pub y: u32,
    pub w: u32,
    pub h: u32,
}

pub struct MatsynthSurfaceHandle {
    surface: Surface,
}

fn pack_material(mat: &Material, baked_normals: Option<Vec<[f32; 3]>>, out: &mut MatsynthMaterialOut) {
    let n = mat.n;
    let count = n * n;
    let normals = baked_normals.unwrap_or_else(|| mat.normals());
    let ao = mat.ao();
    let h_norm = mat.height.normalized();

    let mut min_h = f32::INFINITY;
    let mut max_h = f32::NEG_INFINITY;
    for &h in &mat.height.d {
        if h.is_finite() {
            min_h = min_h.min(h);
            max_h = max_h.max(h);
        }
    }
    if !min_h.is_finite() || !max_h.is_finite() {
        min_h = 0.0;
        max_h = 0.0;
    }

    let mut albedo_rgba = vec![0u8; count * 4];
    let mut normal_rgba = vec![0u8; count * 4];
    let mut orm_rgba = vec![0u8; count * 4];
    let mut height_u16 = vec![0u16; count];

    for i in 0..count {
        let c = mat.albedo[i];
        albedo_rgba[i * 4] = (to_srgb(c[0]) * 255.0 + 0.5).clamp(0.0, 255.0) as u8;
        albedo_rgba[i * 4 + 1] = (to_srgb(c[1]) * 255.0 + 0.5).clamp(0.0, 255.0) as u8;
        albedo_rgba[i * 4 + 2] = (to_srgb(c[2]) * 255.0 + 0.5).clamp(0.0, 255.0) as u8;
        albedo_rgba[i * 4 + 3] = 255;

        let v = normals[i];
        normal_rgba[i * 4] = ((v[0] * 0.5 + 0.5) * 255.0 + 0.5).clamp(0.0, 255.0) as u8;
        normal_rgba[i * 4 + 1] = ((v[1] * 0.5 + 0.5) * 255.0 + 0.5).clamp(0.0, 255.0) as u8;
        normal_rgba[i * 4 + 2] = ((v[2] * 0.5 + 0.5) * 255.0 + 0.5).clamp(0.0, 255.0) as u8;
        normal_rgba[i * 4 + 3] = 255;

        let ao_v = ao.d[i].clamp(0.0, 1.0);
        let rough_v = mat.rough.d[i].clamp(0.0, 1.0);
        let h_v = h_norm.d[i].clamp(0.0, 1.0);
        orm_rgba[i * 4] = (ao_v * 255.0 + 0.5) as u8;
        orm_rgba[i * 4 + 1] = (rough_v * 255.0 + 0.5) as u8;
        orm_rgba[i * 4 + 2] = 0;
        orm_rgba[i * 4 + 3] = (h_v * 255.0 + 0.5) as u8;

        height_u16[i] = (h_v * 65535.0 + 0.5).clamp(0.0, 65535.0) as u16;
    }

    let mut albedo_box = albedo_rgba.into_boxed_slice();
    let mut normal_box = normal_rgba.into_boxed_slice();
    let mut orm_box = orm_rgba.into_boxed_slice();
    let mut height_box = height_u16.into_boxed_slice();

    out.width = n as u32;
    out.height = n as u32;
    out.albedo_rgba8 = albedo_box.as_mut_ptr();
    out.normal_rgba8 = normal_box.as_mut_ptr();
    out.orm_rgba8 = orm_box.as_mut_ptr();
    out.height_u16 = height_box.as_mut_ptr();
    out.min_height_m = min_h;
    out.max_height_m = max_h;

    std::mem::forget(albedo_box);
    std::mem::forget(normal_box);
    std::mem::forget(orm_box);
    std::mem::forget(height_box);
}

fn free_box_slice<T>(ptr: *mut T, len: usize) {
    if ptr.is_null() || len == 0 {
        return;
    }
    // SAFETY: pointer and length were allocated via Box<[T]> in this crate.
    unsafe {
        let slice = std::ptr::slice_from_raw_parts_mut(ptr, len);
        drop(Box::from_raw(slice));
    }
}

fn read_cstr(ptr: *const c_char) -> Option<String> {
    if ptr.is_null() {
        return None;
    }
    // SAFETY: caller passes a valid NUL-terminated UTF-8 string.
    let s = unsafe { CStr::from_ptr(ptr) };
    s.to_str().ok().map(str::to_owned)
}

#[unsafe(no_mangle)]
pub extern "C" fn matsynth_last_error() -> *const c_char {
    LAST_ERROR.with(|cell| cell.borrow().as_ptr())
}

#[unsafe(no_mangle)]
pub extern "C" fn matsynth_preset_count() -> u32 {
    catch_unwind(|| catalog().len() as u32).unwrap_or(0)
}

#[unsafe(no_mangle)]
pub extern "C" fn matsynth_preset_info(index: u32, out_meta: *mut MatsynthPresetMeta) -> u8 {
    if out_meta.is_null() {
        return 0;
    }
    let result = catch_unwind(AssertUnwindSafe(|| {
        let Some(entry) = catalog().get(index as usize) else {
            return 0u8;
        };
        // SAFETY: out_meta was checked non-null; entry pointers have 'static lifetime.
        unsafe {
            *out_meta = MatsynthPresetMeta {
                name: entry.name.as_ptr(),
                display_name: entry.display_name.as_ptr(),
                category: entry.category.as_ptr(),
                description: entry.description.as_ptr(),
                is_core: u8::from(entry.is_core),
            };
        }
        1u8
    }));
    match result {
        Ok(v) => v,
        Err(p) => {
            set_last_error(panic_message(p));
            0
        }
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn matsynth_generate(
    name: *const c_char,
    size: u32,
    seed: u64,
    out: *mut MatsynthMaterialOut,
) -> u8 {
    if out.is_null() {
        set_last_error("matsynth_generate: out is null");
        return 0;
    }
    // SAFETY: out is non-null.
    unsafe {
        *out = MatsynthMaterialOut::empty();
    }
    clear_last_error();

    let result = catch_unwind(AssertUnwindSafe(|| {
        let Some(name_str) = read_cstr(name) else {
            set_last_error("matsynth_generate: invalid preset name");
            return 0u8;
        };
        let n = size.clamp(16, 4096) as usize;
        let mut normals = None;
        let mat = if let Some((m, baked)) = snow_tile::bake(&name_str, n, seed) {
            normals = Some(baked);
            m
        } else if let Some(m) = matsynth::grow(&name_str, n, seed) {
            m
        } else if let Some(mut preset) = matsynth::presets::get(&name_str) {
            *preset.seed() = seed;
            preset.grow(n)
        } else {
            set_last_error(format!("matsynth_generate: unknown preset '{name_str}'"));
            return 0u8;
        };
        // SAFETY: out is non-null and exclusively borrowed for this call.
        unsafe {
            pack_material(&mat, normals, &mut *out);
        }
        1u8
    }));

    match result {
        Ok(v) => v,
        Err(p) => {
            set_last_error(panic_message(p));
            0
        }
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn matsynth_material_free(out: *mut MatsynthMaterialOut) {
    if out.is_null() {
        return;
    }
    let _ = catch_unwind(AssertUnwindSafe(|| {
        // SAFETY: out is non-null and owns buffers created by pack_material.
        let m = unsafe { &mut *out };
        let count = (m.width as usize).saturating_mul(m.height as usize);
        free_box_slice(m.albedo_rgba8, count.saturating_mul(4));
        free_box_slice(m.normal_rgba8, count.saturating_mul(4));
        free_box_slice(m.orm_rgba8, count.saturating_mul(4));
        free_box_slice(m.height_u16, count);
        *m = MatsynthMaterialOut::empty();
    }));
}

#[unsafe(no_mangle)]
pub extern "C" fn matsynth_surface_create(
    name: *const c_char,
    size: u32,
    seed: u64,
) -> *mut MatsynthSurfaceHandle {
    clear_last_error();
    let result = catch_unwind(AssertUnwindSafe(|| {
        let Some(name_str) = read_cstr(name) else {
            set_last_error("matsynth_surface_create: invalid preset name");
            return ptr::null_mut();
        };
        let n = size.clamp(16, 4096) as usize;
        let surface = if let Some(mut preset) = matsynth::presets::get(&name_str) {
            *preset.seed() = seed;
            Surface::from_preset(&preset, n)
        } else if let Some(mat) = matsynth::grow(&name_str, n, seed)
            .or_else(|| snow_tile::bake(&name_str, n, seed).map(|(mat, _)| mat))
        {
            Surface::from_material(mat, vec![Top::Soil; n * n])
        } else {
            set_last_error(format!("matsynth_surface_create: unknown preset '{name_str}'"));
            return ptr::null_mut();
        };
        Box::into_raw(Box::new(MatsynthSurfaceHandle { surface }))
    }));
    match result {
        Ok(p) => p,
        Err(p) => {
            set_last_error(panic_message(p));
            ptr::null_mut()
        }
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn matsynth_surface_destroy(handle: *mut MatsynthSurfaceHandle) {
    if handle.is_null() {
        return;
    }
    let _ = catch_unwind(AssertUnwindSafe(|| {
        // SAFETY: handle was created by matsynth_surface_create.
        unsafe {
            drop(Box::from_raw(handle));
        }
    }));
}

#[unsafe(no_mangle)]
pub extern "C" fn matsynth_surface_tyre_slide(
    handle: *mut MatsynthSurfaceHandle,
    points_xy: *const f32,
    point_count: u32,
    width: f32,
    load: f32,
    slip: f32,
) -> u8 {
    if handle.is_null() || points_xy.is_null() || point_count == 0 {
        set_last_error("matsynth_surface_tyre_slide: invalid arguments");
        return 0;
    }
    let result = catch_unwind(AssertUnwindSafe(|| {
        // SAFETY: handle is valid; points_xy contains point_count * 2 floats.
        let h = unsafe { &mut *handle };
        let raw = unsafe { std::slice::from_raw_parts(points_xy, point_count as usize * 2) };
        let mut path = Vec::with_capacity(point_count as usize);
        for chunk in raw.chunks_exact(2) {
            path.push([chunk[0], chunk[1]]);
        }
        h.surface.apply(&Event::TyreSlide { path, width, load, slip });
        1u8
    }));
    match result {
        Ok(v) => v,
        Err(p) => {
            set_last_error(panic_message(p));
            0
        }
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn matsynth_surface_footstep(
    handle: *mut MatsynthSurfaceHandle,
    pos_x: f32,
    pos_y: f32,
    heading: f32,
    size: f32,
    weight: f32,
) -> u8 {
    if handle.is_null() {
        return 0;
    }
    let result = catch_unwind(AssertUnwindSafe(|| {
        // SAFETY: handle is valid.
        let h = unsafe { &mut *handle };
        h.surface.apply(&Event::Footstep {
            pos: [pos_x, pos_y],
            heading,
            size,
            weight,
        });
        1u8
    }));
    match result {
        Ok(v) => v,
        Err(p) => {
            set_last_error(panic_message(p));
            0
        }
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn matsynth_surface_splash(
    handle: *mut MatsynthSurfaceHandle,
    pos_x: f32,
    pos_y: f32,
    radius: f32,
    water_mm: f32,
    mud: f32,
) -> u8 {
    if handle.is_null() {
        return 0;
    }
    let result = catch_unwind(AssertUnwindSafe(|| {
        // SAFETY: handle is valid.
        let h = unsafe { &mut *handle };
        h.surface.apply(&Event::Splash {
            pos: [pos_x, pos_y],
            radius,
            water: water_mm,
            mud,
        });
        1u8
    }));
    match result {
        Ok(v) => v,
        Err(p) => {
            set_last_error(panic_message(p));
            0
        }
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn matsynth_surface_rain(handle: *mut MatsynthSurfaceHandle, mm: f32) -> u8 {
    if handle.is_null() {
        return 0;
    }
    let result = catch_unwind(AssertUnwindSafe(|| {
        // SAFETY: handle is valid.
        let h = unsafe { &mut *handle };
        h.surface.apply(&Event::Rain { mm });
        1u8
    }));
    match result {
        Ok(v) => v,
        Err(p) => {
            set_last_error(panic_message(p));
            0
        }
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn matsynth_surface_dig(
    handle: *mut MatsynthSurfaceHandle,
    pos_x: f32,
    pos_y: f32,
    radius: f32,
    depth: f32,
) -> u8 {
    if handle.is_null() {
        return 0;
    }
    let result = catch_unwind(AssertUnwindSafe(|| {
        // SAFETY: handle is valid.
        let h = unsafe { &mut *handle };
        h.surface.apply(&Event::Dig {
            pos: [pos_x, pos_y],
            radius,
            depth,
        });
        1u8
    }));
    match result {
        Ok(v) => v,
        Err(p) => {
            set_last_error(panic_message(p));
            0
        }
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn matsynth_surface_advance(handle: *mut MatsynthSurfaceHandle, dt: f32) -> u8 {
    if handle.is_null() {
        return 0;
    }
    let result = catch_unwind(AssertUnwindSafe(|| {
        // SAFETY: handle is valid.
        let h = unsafe { &mut *handle };
        h.surface.advance(dt);
        1u8
    }));
    match result {
        Ok(v) => v,
        Err(p) => {
            set_last_error(panic_message(p));
            0
        }
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn matsynth_surface_bake(
    handle: *mut MatsynthSurfaceHandle,
    out_material: *mut MatsynthMaterialOut,
    out_dirty_rects: *mut *mut MatsynthDirtyRect,
    out_dirty_count: *mut u32,
) -> u8 {
    if handle.is_null() || out_material.is_null() {
        set_last_error("matsynth_surface_bake: null handle or out_material");
        return 0;
    }
    // SAFETY: out_material is non-null.
    unsafe {
        *out_material = MatsynthMaterialOut::empty();
        if !out_dirty_rects.is_null() {
            *out_dirty_rects = ptr::null_mut();
        }
        if !out_dirty_count.is_null() {
            *out_dirty_count = 0;
        }
    }
    let result = catch_unwind(AssertUnwindSafe(|| {
        // SAFETY: handle is valid.
        let h = unsafe { &mut *handle };
        let rects: Vec<Rect> = h.surface.bake();
        let mat = h.surface.material();
        // SAFETY: out_material is non-null.
        unsafe {
            pack_material(&mat, None, &mut *out_material);
        }
        if !out_dirty_rects.is_null() && !out_dirty_count.is_null() && !rects.is_empty() {
            let packed: Vec<MatsynthDirtyRect> = rects
                .into_iter()
                .map(|r| MatsynthDirtyRect {
                    x: r.x as u32,
                    y: r.y as u32,
                    w: r.w as u32,
                    h: r.h as u32,
                })
                .collect();
            let count = packed.len() as u32;
            let mut b = packed.into_boxed_slice();
            // SAFETY: out_dirty_rects and out_dirty_count are non-null.
            unsafe {
                *out_dirty_rects = b.as_mut_ptr();
                *out_dirty_count = count;
            }
            std::mem::forget(b);
        }
        1u8
    }));
    match result {
        Ok(v) => v,
        Err(p) => {
            set_last_error(panic_message(p));
            0
        }
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn matsynth_dirty_rects_free(rects: *mut MatsynthDirtyRect, count: u32) {
    let _ = catch_unwind(AssertUnwindSafe(|| {
        free_box_slice(rects, count as usize);
    }));
}
