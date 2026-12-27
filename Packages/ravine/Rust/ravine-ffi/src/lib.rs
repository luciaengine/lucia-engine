// C ABI wrapper around the MIT-licensed Ravine crate (diffusionstudio/procedural-webgpu-vegitation).
// Copyright (c) 2026 DIffusion Studio Inc. See Packages/ravine/Licenses/Ravine-MIT.txt.
#![allow(clippy::missing_safety_doc)]

use ravine::{
    camera::Camera,
    drift::Drift,
    geology::Stone,
    lighting,
    math::v,
    render::{NativeMetalOutput, Renderer},
};
use std::{
    ffi::{CStr, CString, c_char, c_void},
    panic::{AssertUnwindSafe, catch_unwind},
    ptr,
    slice,
};

pub struct RavineHandle {
    stone: Stone,
    drift: Drift,
    camera: Camera,
    gfx: Renderer,
    last_error: Option<CString>,
}

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct RavineNativeOutputC {
    pub device: *mut c_void,
    pub queue: *mut c_void,
    pub hdr_texture: *mut c_void,
    pub depth_texture: *mut c_void,
    pub width: u32,
    pub height: u32,
}

impl From<NativeMetalOutput> for RavineNativeOutputC {
    fn from(o: NativeMetalOutput) -> Self {
        Self {
            device: o.device,
            queue: o.queue,
            hdr_texture: o.hdr_texture,
            depth_texture: o.depth_texture,
            width: o.width,
            height: o.height,
        }
    }
}

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct RavineCameraParamsC {
    pub eye: [f32; 3],
    pub forward: [f32; 3],
    pub up: [f32; 3],
    pub velocity: [f32; 3],
    pub fov_y_rad: f32,
    pub dt_seconds: f32,
    pub include_sky: u8,
    pub upstream_filmic: u8,
    pub render_preview: u8,
    pub exposure_scale: f32,
}

pub type RavineProgressFn = Option<extern "C" fn(percent: u8, stage: *const c_char, user: *mut c_void)>;

fn write_error(out_err: *mut c_char, out_err_cap: usize, msg: &str) {
    if out_err.is_null() || out_err_cap == 0 {
        return;
    }
    let bytes = msg.as_bytes();
    let n = bytes.len().min(out_err_cap - 1);
    unsafe {
        ptr::copy_nonoverlapping(bytes.as_ptr(), out_err.cast::<u8>(), n);
        *out_err.add(n) = 0;
    }
}

fn set_handle_error(handle: &mut RavineHandle, msg: String) {
    handle.last_error = CString::new(msg).ok();
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ravine_create(
    width: u32,
    height: u32,
    progress_cb: RavineProgressFn,
    progress_user: *mut c_void,
    out_error: *mut c_char,
    out_error_cap: usize,
) -> *mut RavineHandle {
    let result = catch_unwind(AssertUnwindSafe(|| -> Result<RavineHandle, String> {
        let mut notify = |pct: u8, stage: &'static str| {
            if let Some(cb) = progress_cb {
                if let Ok(cs) = CString::new(stage) {
                    cb(pct, cs.as_ptr(), progress_user);
                }
            }
        };
        notify(5, "Shaping the ravine");
        let stone = Stone::new();
        let (mut ground, leaves, cover) = ravine::generate_sync(&stone, &mut notify);
        notify(73, "Tracing the light");
        let camera = Camera::in_gorge(&mut ground[0]);
        let field = lighting::voxelize(&stone, ground.each_ref(), &leaves);
        let channel = ravine::hydraulics::bathymetry(&stone);
        notify(76, "Preparing the water");
        let gfx = Renderer::new_offscreen(
            width.max(64),
            height.max(64),
            ground,
            leaves,
            bytemuck::cast_slice(&field),
            &cover.0,
            bytemuck::cast_slice(&channel),
            &stone,
            &mut notify,
        )?;
        let drift = Drift::new(&stone);
        notify(100, "Ready");
        Ok(RavineHandle {
            stone,
            drift,
            camera,
            gfx,
            last_error: None,
        })
    }));

    match result {
        Ok(Ok(handle)) => Box::into_raw(Box::new(handle)),
        Ok(Err(err)) => {
            write_error(out_error, out_error_cap, &err);
            ptr::null_mut()
        }
        Err(_) => {
            write_error(out_error, out_error_cap, "Rust panic during ravine_create");
            ptr::null_mut()
        }
    }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ravine_destroy(handle: *mut RavineHandle) {
    if handle.is_null() {
        return;
    }
    let _ = catch_unwind(AssertUnwindSafe(|| unsafe {
        drop(Box::from_raw(handle));
    }));
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ravine_resize(handle: *mut RavineHandle, width: u32, height: u32) {
    if handle.is_null() {
        return;
    }
    let _ = catch_unwind(AssertUnwindSafe(|| unsafe {
        (*handle).gfx.resize(width.max(64), height.max(64), 1.0);
    }));
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ravine_reset_temporal(handle: *mut RavineHandle, time_seconds: f32) {
    if handle.is_null() {
        return;
    }
    let _ = catch_unwind(AssertUnwindSafe(|| unsafe {
        (*handle).gfx.reset_temporal(time_seconds.max(0.0));
    }));
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ravine_render_frame(
    handle: *mut RavineHandle,
    params: *const RavineCameraParamsC,
    out_native: *mut RavineNativeOutputC,
) -> u8 {
    if handle.is_null() || params.is_null() {
        return 0;
    }
    let res = catch_unwind(AssertUnwindSafe(|| unsafe {
        let h = &mut *handle;
        let p = &*params;
        let eye = v(p.eye[0], p.eye[1], p.eye[2]);
        let fwd = v(p.forward[0], p.forward[1], p.forward[2]);
        let up = v(p.up[0], p.up[1], p.up[2]);
        let vel = v(p.velocity[0], p.velocity[1], p.velocity[2]);
        h.camera.sync_external(eye, fwd, vel, p.dt_seconds);
        let exposure = if p.exposure_scale.is_finite() && p.exposure_scale > 0.0 {
            p.exposure_scale
        } else {
            1.0
        };
        h.gfx.draw_external(
            &h.camera,
            up,
            p.fov_y_rad,
            p.dt_seconds,
            &mut h.drift,
            &h.stone,
            p.include_sky != 0,
            exposure,
            p.upstream_filmic != 0,
            p.render_preview != 0,
        );
        if !out_native.is_null() {
            *out_native = h.gfx.native_metal_output().into();
        }
        1u8
    }));
    res.unwrap_or(0)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ravine_wait_idle(handle: *mut RavineHandle) {
    if handle.is_null() {
        return;
    }
    let _ = catch_unwind(AssertUnwindSafe(|| unsafe {
        (*handle).gfx.wait_idle();
    }));
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ravine_readback_hdr_and_depth(
    handle: *mut RavineHandle,
    out_hdr_rgba16f: *mut u8,
    hdr_bytes: usize,
    out_depth_r32f: *mut u8,
    depth_bytes: usize,
) -> u8 {
    if handle.is_null() || out_hdr_rgba16f.is_null() || out_depth_r32f.is_null() {
        return 0;
    }
    let res = catch_unwind(AssertUnwindSafe(|| unsafe {
        let h = &mut *handle;
        match h.gfx.readback_hdr_and_depth() {
            Ok((hdr, depth)) => {
                if hdr.len() > hdr_bytes || depth.len() > depth_bytes {
                    set_handle_error(h, "Readback output buffer too small".to_string());
                    return 0u8;
                }
                slice::from_raw_parts_mut(out_hdr_rgba16f, hdr.len()).copy_from_slice(&hdr);
                slice::from_raw_parts_mut(out_depth_r32f, depth.len()).copy_from_slice(&depth);
                1u8
            }
            Err(err) => {
                set_handle_error(h, err);
                0u8
            }
        }
    }));
    res.unwrap_or(0)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ravine_readback_rgba8(
    handle: *mut RavineHandle,
    out_rgba8: *mut u8,
    out_bytes: usize,
) -> u8 {
    if handle.is_null() || out_rgba8.is_null() {
        return 0;
    }
    let res = catch_unwind(AssertUnwindSafe(|| unsafe {
        let h = &mut *handle;
        match h.gfx.readback_rgba8() {
            Ok(pixels) => {
                if pixels.len() > out_bytes {
                    set_handle_error(h, "RGBA8 readback buffer too small".to_string());
                    return 0u8;
                }
                slice::from_raw_parts_mut(out_rgba8, pixels.len()).copy_from_slice(&pixels);
                1u8
            }
            Err(err) => {
                set_handle_error(h, err);
                0u8
            }
        }
    }));
    res.unwrap_or(0)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ravine_size(handle: *const RavineHandle, out_w: *mut u32, out_h: *mut u32) {
    if handle.is_null() {
        return;
    }
    let _ = catch_unwind(AssertUnwindSafe(|| unsafe {
        let (w, h) = (*handle).gfx.size();
        if !out_w.is_null() {
            *out_w = w;
        }
        if !out_h.is_null() {
            *out_h = h;
        }
    }));
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ravine_latency_ms(handle: *const RavineHandle) -> f32 {
    if handle.is_null() {
        return 0.0;
    }
    catch_unwind(AssertUnwindSafe(|| unsafe { (*handle).gfx.latency_ms() })).unwrap_or(0.0)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ravine_bed_height(handle: *const RavineHandle, x: f32, z: f32) -> f32 {
    let _ = handle;
    catch_unwind(|| ravine::geology::bed(x, z)).unwrap_or(0.0)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ravine_stone_sdf(handle: *const RavineHandle, x: f32, y: f32, z: f32) -> f32 {
    if handle.is_null() {
        return 0.0;
    }
    catch_unwind(AssertUnwindSafe(|| unsafe {
        (*handle).stone.dist(v(x, y, z))
    }))
    .unwrap_or(0.0)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ravine_last_error(handle: *const RavineHandle) -> *const c_char {
    if handle.is_null() {
        return ptr::null();
    }
    catch_unwind(AssertUnwindSafe(|| unsafe {
        match &(*handle).last_error {
            Some(s) => s.as_ptr(),
            None => ptr::null(),
        }
    }))
    .unwrap_or(ptr::null())
}

// Keep unused CStr warning suppressed cleanly for future string helpers.
#[allow(dead_code)]
fn _unused(_p: *const c_char) -> Option<&'static str> {
    if _p.is_null() {
        None
    } else {
        unsafe { CStr::from_ptr(_p).to_str().ok() }
    }
}
