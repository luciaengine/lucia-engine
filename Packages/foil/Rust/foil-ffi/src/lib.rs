use std::ffi::CString;
use std::os::raw::c_char;
use std::panic::{catch_unwind, AssertUnwindSafe};
use std::slice;
use std::time::Instant;

use foil_core::{unwrap_and_pack, MeshInput, UnwrapConfig};

#[repr(C)]
pub struct FoilUnwrapConfig {
    pub margin_px: u32,
    pub resolution: u32,
    pub sd_limit: f32,
    pub rays_per_edge: u32,
    pub max_split_depth: u32,
    pub fast_mode: u8,
    pub weld_positions: u8,
}

#[repr(C)]
pub struct FoilUnwrapResult {
    pub uvs: *mut f32,
    pub uv_count: u32,
    pub face_positions: *mut u32,
    pub face_uvs: *mut u32,
    pub face_count: u32,
    pub chart_count: u32,
    pub pack_scale: f32,
    pub runtime_ms: f64,
    pub error_message: *mut c_char,
}

fn empty_result() -> FoilUnwrapResult {
    FoilUnwrapResult {
        uvs: std::ptr::null_mut(),
        uv_count: 0,
        face_positions: std::ptr::null_mut(),
        face_uvs: std::ptr::null_mut(),
        face_count: 0,
        chart_count: 0,
        pack_scale: 0.0,
        runtime_ms: 0.0,
        error_message: std::ptr::null_mut(),
    }
}

fn make_c_error(message: &str) -> *mut c_char {
    let clean = message.replace('\0', " ");
    match CString::new(clean) {
        Ok(cstr) => cstr.into_raw(),
        Err(_) => std::ptr::null_mut(),
    }
}

fn into_raw_slice<T>(values: Vec<T>) -> (*mut T, u32) {
    let count = values.len();
    if count == 0 {
        return (std::ptr::null_mut(), 0);
    }
    let boxed: Box<[T]> = values.into_boxed_slice();
    let ptr = Box::into_raw(boxed) as *mut T;
    (ptr, count as u32)
}

unsafe fn unwrap_impl(
    positions_ptr: *const f32,
    vertex_count: u32,
    indices_ptr: *const u32,
    face_count: u32,
    forced_seams_ptr: *const u32,
    forced_seam_count: u32,
    face_groups_ptr: *const u32,
    face_group_count: u32,
    config_ptr: *const FoilUnwrapConfig,
    out_result: *mut FoilUnwrapResult,
) -> i32 {
    if out_result.is_null() {
        return 0;
    }
    *out_result = empty_result();

    if positions_ptr.is_null() || indices_ptr.is_null() || vertex_count == 0 || face_count == 0 {
        (*out_result).error_message = make_c_error("foil: empty or null mesh buffers");
        return 0;
    }

    let vcount = vertex_count as usize;
    let fcount = face_count as usize;
    let raw_positions = slice::from_raw_parts(positions_ptr, vcount * 3);
    let raw_indices = slice::from_raw_parts(indices_ptr, fcount * 3);

    let mut positions = Vec::with_capacity(vcount);
    for i in 0..vcount {
        let base = i * 3;
        positions.push([
            raw_positions[base] as f64,
            raw_positions[base + 1] as f64,
            raw_positions[base + 2] as f64,
        ]);
    }

    let mut faces = Vec::with_capacity(fcount);
    for i in 0..fcount {
        let base = i * 3;
        faces.push([
            raw_indices[base] as usize,
            raw_indices[base + 1] as usize,
            raw_indices[base + 2] as usize,
        ]);
    }

    let mut forced_seams = Vec::new();
    if forced_seam_count > 0 && !forced_seams_ptr.is_null() {
        let scount = forced_seam_count as usize;
        let raw_seams = slice::from_raw_parts(forced_seams_ptr, scount * 2);
        forced_seams.reserve(scount);
        for i in 0..scount {
            let base = i * 2;
            forced_seams.push([raw_seams[base] as usize, raw_seams[base + 1] as usize]);
        }
    }

    let face_groups = if face_group_count == face_count && face_group_count > 0 && !face_groups_ptr.is_null() {
        slice::from_raw_parts(face_groups_ptr, fcount).to_vec()
    } else {
        Vec::new()
    };

    let mut cfg = UnwrapConfig::default();
    if !config_ptr.is_null() {
        let c = &*config_ptr;
        cfg.margin_px = c.margin_px as usize;
        cfg.resolution = (c.resolution.max(1)) as usize;
        if c.sd_limit.is_finite() && c.sd_limit > 1.0 {
            cfg.sd_limit = c.sd_limit as f64;
        }
        if c.rays_per_edge > 0 {
            cfg.rays_per_edge = c.rays_per_edge as usize;
        }
        if c.max_split_depth > 0 {
            cfg.max_split_depth = c.max_split_depth as usize;
        }
        cfg.fast_mode = c.fast_mode != 0;
        cfg.weld_positions = c.weld_positions != 0;
    }

    let input = MeshInput {
        positions,
        faces,
        forced_seams,
        face_groups,
    };

    let start = Instant::now();
    match unwrap_and_pack(&input, &cfg) {
        Ok((output, stats)) => {
            let elapsed_ms = start.elapsed().as_secs_f64() * 1000.0;
            let mut uvs_flat = Vec::with_capacity(output.uvs.len() * 2);
            for uv in &output.uvs {
                uvs_flat.push(uv[0] as f32);
                uvs_flat.push(uv[1] as f32);
            }
            let out_face_count = output.face_positions.len();
            let mut face_pos_flat = Vec::with_capacity(out_face_count * 3);
            for fp in &output.face_positions {
                face_pos_flat.push(fp[0] as u32);
                face_pos_flat.push(fp[1] as u32);
                face_pos_flat.push(fp[2] as u32);
            }
            let mut face_uv_flat = Vec::with_capacity(output.face_uvs.len() * 3);
            for fu in &output.face_uvs {
                face_uv_flat.push(fu[0] as u32);
                face_uv_flat.push(fu[1] as u32);
                face_uv_flat.push(fu[2] as u32);
            }

            let (uvs_ptr, _) = into_raw_slice(uvs_flat);
            let (fp_ptr, _) = into_raw_slice(face_pos_flat);
            let (fu_ptr, _) = into_raw_slice(face_uv_flat);

            (*out_result).uvs = uvs_ptr;
            (*out_result).uv_count = output.uvs.len() as u32;
            (*out_result).face_positions = fp_ptr;
            (*out_result).face_uvs = fu_ptr;
            (*out_result).face_count = out_face_count as u32;
            (*out_result).chart_count = stats.chart_count as u32;
            (*out_result).pack_scale = stats.pack_scale as f32;
            (*out_result).runtime_ms = elapsed_ms;
            (*out_result).error_message = std::ptr::null_mut();
            1
        }
        Err(err) => {
            (*out_result).error_message = make_c_error(&err);
            0
        }
    }
}

#[no_mangle]
pub unsafe extern "C" fn foil_unwrap_and_pack(
    positions_ptr: *const f32,
    vertex_count: u32,
    indices_ptr: *const u32,
    face_count: u32,
    forced_seams_ptr: *const u32,
    forced_seam_count: u32,
    face_groups_ptr: *const u32,
    face_group_count: u32,
    config_ptr: *const FoilUnwrapConfig,
    out_result: *mut FoilUnwrapResult,
) -> i32 {
    let outcome = catch_unwind(AssertUnwindSafe(|| {
        unwrap_impl(
            positions_ptr,
            vertex_count,
            indices_ptr,
            face_count,
            forced_seams_ptr,
            forced_seam_count,
            face_groups_ptr,
            face_group_count,
            config_ptr,
            out_result,
        )
    }));
    match outcome {
        Ok(code) => code,
        Err(_) => {
            if !out_result.is_null() {
                *out_result = empty_result();
                (*out_result).error_message = make_c_error("foil: internal unwrap panic");
            }
            0
        }
    }
}

#[no_mangle]
pub unsafe extern "C" fn foil_free_result(result: *mut FoilUnwrapResult) {
    if result.is_null() {
        return;
    }
    let r = &mut *result;
    if !r.uvs.is_null() && r.uv_count > 0 {
        let len = (r.uv_count as usize) * 2;
        let _ = Box::from_raw(std::ptr::slice_from_raw_parts_mut(r.uvs, len));
    }
    if !r.face_positions.is_null() && r.face_count > 0 {
        let len = (r.face_count as usize) * 3;
        let _ = Box::from_raw(std::ptr::slice_from_raw_parts_mut(r.face_positions, len));
    }
    if !r.face_uvs.is_null() && r.face_count > 0 {
        let len = (r.face_count as usize) * 3;
        let _ = Box::from_raw(std::ptr::slice_from_raw_parts_mut(r.face_uvs, len));
    }
    if !r.error_message.is_null() {
        let _ = CString::from_raw(r.error_message);
    }
    *r = empty_result();
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::ffi::CStr;

    #[test]
    fn unwraps_unit_cube_over_ffi() {
        let positions: [f32; 24] = [
            -0.5, -0.5, -0.5,
             0.5, -0.5, -0.5,
             0.5,  0.5, -0.5,
            -0.5,  0.5, -0.5,
            -0.5, -0.5,  0.5,
             0.5, -0.5,  0.5,
             0.5,  0.5,  0.5,
            -0.5,  0.5,  0.5,
        ];
        let indices: [u32; 36] = [
            0, 2, 1, 0, 3, 2,
            4, 5, 6, 4, 6, 7,
            0, 1, 5, 0, 5, 4,
            1, 2, 6, 1, 6, 5,
            2, 3, 7, 2, 7, 6,
            3, 0, 4, 3, 4, 7,
        ];
        let cfg = FoilUnwrapConfig {
            margin_px: 4,
            resolution: 512,
            sd_limit: 4.2,
            rays_per_edge: 12,
            max_split_depth: 4,
            fast_mode: 0,
            weld_positions: 1,
        };
        let mut res = empty_result();
        let ok = unsafe {
            foil_unwrap_and_pack(
                positions.as_ptr(),
                8,
                indices.as_ptr(),
                12,
                std::ptr::null(),
                0,
                std::ptr::null(),
                0,
                &cfg,
                &mut res,
            )
        };
        assert_eq!(ok, 1);
        assert!(res.uv_count >= 8);
        assert_eq!(res.face_count, 12);
        assert!(res.chart_count >= 1);
        let uvs = unsafe { slice::from_raw_parts(res.uvs, (res.uv_count as usize) * 2) };
        for &v in uvs {
            assert!(v.is_finite() && (0.0..=1.0).contains(&v), "uv out of range: {v}");
        }
        unsafe { foil_free_result(&mut res) };
        assert!(res.uvs.is_null());
    }

    #[test]
    fn reports_invalid_index_error_cleanly() {
        let positions: [f32; 9] = [0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0, 0.0];
        let indices: [u32; 3] = [0, 1, 99];
        let mut res = empty_result();
        let ok = unsafe {
            foil_unwrap_and_pack(
                positions.as_ptr(),
                3,
                indices.as_ptr(),
                1,
                std::ptr::null(),
                0,
                std::ptr::null(),
                0,
                std::ptr::null(),
                &mut res,
            )
        };
        assert_eq!(ok, 0);
        assert!(!res.error_message.is_null());
        let msg = unsafe { CStr::from_ptr(res.error_message) }.to_string_lossy().into_owned();
        assert!(msg.contains("outside"), "unexpected error: {msg}");
        unsafe { foil_free_result(&mut res) };
        assert!(res.error_message.is_null());
    }
}
