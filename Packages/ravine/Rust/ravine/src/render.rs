mod aeration;
mod bubble_light;
mod caustics;
mod illumination;
mod jumps;
mod meter;
mod moss;
mod opacity;
mod order;
mod plunge;
mod radiance;
mod rings;
mod shelf;
mod stream;
mod strikes;
mod wash;
mod wind;
use crate::{camera::Camera, math::*, mesh::*};
use bytemuck::{Pod, Zeroable};
use caustics::LightFocus;
use glam::{Mat4, Vec4};
use illumination::LightBake;
use std::sync::{
    Arc,
    atomic::{AtomicU32, Ordering},
};
#[cfg(target_arch = "wasm32")]
use wasm_bindgen::JsValue;
#[cfg(target_arch = "wasm32")]
use web_sys::HtmlCanvasElement;
use wgpu::{util::DeviceExt, *};

#[cfg(target_arch = "wasm32")]
#[wasm_bindgen::prelude::wasm_bindgen]
extern "C" {
    #[wasm_bindgen::prelude::wasm_bindgen(js_namespace = performance, js_name = now)]
    fn now_ms() -> f64;
}

#[cfg(not(target_arch = "wasm32"))]
fn now_ms() -> f64 {
    static START: std::sync::OnceLock<std::time::Instant> = std::sync::OnceLock::new();
    START.get_or_init(std::time::Instant::now).elapsed().as_secs_f64() * 1000.0
}

#[cfg(not(target_arch = "wasm32"))]
#[derive(Clone, Copy, Debug, Default)]
pub struct NativeMetalOutput {
    pub device: *mut std::ffi::c_void,
    pub queue: *mut std::ffi::c_void,
    pub hdr_texture: *mut std::ffi::c_void,
    pub depth_texture: *mut std::ffi::c_void,
    pub width: u32,
    pub height: u32,
}

#[cfg(not(target_arch = "wasm32"))]
#[derive(Clone, Copy)]
struct OffscreenConfig {
    width: u32,
    height: u32,
    format: Format,
}

#[cfg(not(target_arch = "wasm32"))]
struct OutputSlot {
    hdr_tex: Texture,
    hdr_view: TextureView,
    depth_tex: Texture,
    depth_view: TextureView,
}

#[cfg(not(target_arch = "wasm32"))]
impl OutputSlot {
    fn new(d: &Device, width: u32, height: u32) -> Self {
        let usage = TextureUsages::RENDER_ATTACHMENT
            | TextureUsages::TEXTURE_BINDING
            | TextureUsages::COPY_SRC;
        let hdr_tex = d.create_texture(&TextureDescriptor {
            label: Some("Ravine HDR Output"),
            size: Extent3d {
                width,
                height,
                depth_or_array_layers: 1,
            },
            mip_level_count: 1,
            sample_count: 1,
            dimension: TextureDimension::D2,
            format: HDR,
            usage,
            view_formats: &[],
            texture_binding_view_dimension: None,
        });
        let depth_tex = d.create_texture(&TextureDescriptor {
            label: Some("Ravine Linear Depth Output"),
            size: Extent3d {
                width,
                height,
                depth_or_array_layers: 1,
            },
            mip_level_count: 1,
            sample_count: 1,
            dimension: TextureDimension::D2,
            format: Format::R32Float,
            usage,
            view_formats: &[],
            texture_binding_view_dimension: None,
        });
        let hdr_view = hdr_tex.create_view(&Default::default());
        let depth_view = depth_tex.create_view(&Default::default());
        Self {
            hdr_tex,
            hdr_view,
            depth_tex,
            depth_view,
        }
    }
}

#[cfg(not(target_arch = "wasm32"))]
const OUTPUT_RING_SIZE: usize = 4;

#[cfg(not(target_arch = "wasm32"))]
fn build_lucia_post_source() -> String {
    let hdr_tail_anchor = "    c*=exposureMeter.y*(1.09-0.089*radius);";
    let filmic_end_anchor = "    return vec4f(c,1.);";
    let lens_sig = "@fragment fn lens(a:Quad)->@location(0) vec4f{";
    let lens_start = POST
        .find(lens_sig)
        .expect("Expected lens entry point in shaders/post.wgsl");
    let lens_body = &POST[lens_start + lens_sig.len()..];
    let tail_pos = lens_body
        .find(hdr_tail_anchor)
        .expect("Expected exposure multiply anchor in shaders/post.wgsl");
    let end_pos = lens_body
        .find(filmic_end_anchor)
        .expect("Expected return anchor in shaders/post.wgsl");

    let hdr_prefix = &lens_body[..tail_pos];
    let filmic_prefix = &lens_body[..end_pos];

    format!(
        r#"{POST}
struct LuciaOut {{
    @location(0) hdr: vec4f,
    @location(1) depth: f32,
}}
@group(3) @binding(0) var<uniform> luciaParams: vec4f;

@fragment fn lensHdr(a:Quad)->LuciaOut{{
{hdr_prefix}    c*=exposureMeter.y*(1.09-0.089*radius);
    let alpha = select(covCenter, 1.0, luciaParams.y >= 0.5);
    let dist = select(max(0.0, focus.a), 105.0, alpha <= 0.004 && luciaParams.y < 0.5);
    return LuciaOut(vec4f(max(c * luciaParams.x, vec3f(0.0)) * alpha, alpha), dist);
}}

@fragment fn lensFilmic(a:Quad)->LuciaOut{{
{filmic_prefix}    let alpha = select(covCenter, 1.0, luciaParams.y >= 0.5);
    let dist = select(max(0.0, focus.a), 105.0, alpha <= 0.004 && luciaParams.y < 0.5);
    let lin = pow(clamp(c, vec3f(0.0), vec3f(1.0)), vec3f(2.2)) * luciaParams.x * alpha;
    return LuciaOut(vec4f(lin, alpha), dist);
}}
"#
    )
}

type Format = TextureFormat;
const HDR: Format = Format::Rgba16Float;
const DEPTH: Format = Format::Depth32Float;
const SHADOW: u32 = 4096;
const COMMON: &str = concat!(
    include_str!("../shaders/globals.wgsl"),
    include_str!("../shaders/common.wgsl")
);
const CACHE: &str = include_str!("../shaders/cache.wgsl");
const ENV: &str = include_str!("../shaders/environment.wgsl");
const GAS: &str = include_str!("../shaders/gas.wgsl");
const WAVES: &str = include_str!("../shaders/waves.wgsl");
const FLOATING: &str = include_str!("../shaders/floating.wgsl");
const SHEET: &str = include_str!("../shaders/sheet.wgsl");
const FLIGHT: &str = concat!(
    include_str!("../shaders/contacts.wgsl"),
    include_str!("../shaders/flight.wgsl")
);
const RIVER: &str = include_str!("../shaders/river.wgsl");
const WATER: &str = include_str!("../shaders/water.wgsl");
const SCENE: &str = concat!(
    include_str!("../shaders/wind.wgsl"),
    include_str!("../shaders/scene.wgsl"),
    include_str!("../shaders/moss.wgsl")
);
const COMPOSE: &str = include_str!("../shaders/compose.wgsl");
const POST: &str = include_str!("../shaders/post.wgsl");

#[repr(C)]
#[derive(Default, Copy, Clone, Pod, Zeroable)]
struct Globals {
    vp: [f32; 16],
    inv: [f32; 16],
    sun: [f32; 16],
    sky: [f32; 16],
    history: [f32; 16],
    eye: [f32; 4],
    light: [f32; 4],
    res: [f32; 4],
    motion: [f32; 4],
    wake: [f32; 4],
    sample: [f32; 4],
    windows: [[f32; 16]; 6],
    sources: [[f32; 4]; 6],
    mirror: [f32; 16],
    dome_shift: [f32; 4],
    cascade: [f32; 4],
    lip: [f32; 4],
    rock_pools: [[f32; 4]; radiance::REACH.len()],
    prior_eye: [f32; 4],
    wind_origin: [f32; 4],
    breeze: [f32; 4],
    sky_mode: [f32; 4],
}

struct Batch {
    vb: Buffer,
    full: Elements,
    proxy: Option<Elements>,
}
struct Cell {
    center: V,
    radius: V,
    indices: std::ops::Range<u32>,
    fixed: bool,
}
#[derive(Clone, Copy)]
enum Subject {
    Terrain,
    Leaf,
    Flow,
}
impl Subject {
    fn fixed(self, tag: u8) -> bool {
        match self {
            Self::Terrain => !matches!(tag, WOOD | AERIAL | CULM | CAMBIUM | WOUND),
            Self::Leaf => tag & 7 == LITTER,
            Self::Flow => tag != FALL,
        }
    }
}

#[derive(Clone, Copy)]
enum View {
    Solid,
    Fixed,
    Mobile,
    Dome,
    Mirror(f32),
    Camera(V),
}
struct Elements {
    ib: Buffer,
    ranges: Vec<Cell>,
}

impl Batch {
    fn new(device: &Device, mut m: Mesh, subject: Subject) -> Self {
        m.finish();
        let vb = device.create_buffer_init(&util::BufferInitDescriptor {
            label: None,
            contents: bytemuck::cast_slice(&m.verts),
            usage: BufferUsages::VERTEX,
        });
        Self {
            vb,
            full: Elements::new(device, &m.verts, m.idx, &m.parts, false, subject),
            proxy: (!m.proxy.is_empty())
                .then(|| Elements::new(device, &m.verts, m.proxy, &m.parts, true, subject)),
        }
    }
    fn draw(&self, pass: &mut RenderPass, vp: Mat4, view: View) {
        pass.set_vertex_buffer(0, self.vb.slice(..));
        match view {
            // The camera and its shadows see identical silhouettes at
            // every point along a flight. Switching a whole cell of leaf
            // tips at once was visible even several metres downstream.
            View::Camera(_) | View::Solid | View::Dome | View::Fixed | View::Mobile => {
                self.full.draw(pass, vp, view)
            }
            // The submerged layer has no separate silhouette mesh.
            // Seen from below, it reflects on the underside in full.
            View::Mirror(_) => self
                .proxy
                .as_ref()
                .unwrap_or(&self.full)
                .draw(pass, vp, view),
        }
    }
}
impl Elements {
    fn new(
        device: &Device,
        verts: &[Vertex],
        indices: Vec<u32>,
        parts: &[Part],
        proxy: bool,
        subject: Subject,
    ) -> Self {
        // Reorder by spatial cell once. Visible runs become contiguous index ranges.
        const GRID: usize = CELL_COUNT;
        // A counting pass and a prefix sum give every bin its final
        // location. This keeps only one extra set of indices in Wasm.
        let visit = |emit: &mut dyn FnMut(usize, &[u32])| {
            let mut append = |root: u32, triangles: &[u32]| {
                let vertex = &verts[root as usize];
                let p = vertex.pos();
                let kind = vertex.tint[3];
                // Store all static casters next to each other. The fixed
                // bank can be replayed without the trees, or conversely.
                // This also keeps falling water out of the flat pool bins.
                let layer = if subject.fixed(kind) { 0 } else { GRID };
                // Tighten the frustum bounds around dense, nearby detail.
                // Sort the children consecutively to preserve long draw runs.
                let part = if p.x.abs() < 6.
                    && p.y < 8.
                    && p.z < 10.
                    && p.z > -26.
                    && !(matches!(subject, Subject::Flow) && kind == FALL)
                {
                    let [x, y, z] = p.floor().as_ivec3().to_array();
                    ((x & 1) + 2 * (y & 1) + 4 * (z & 1)) as usize
                } else {
                    0
                };
                emit((cell_index(p) + layer) * 8 + part, triangles);
            };
            let mut cursor = 0;
            for part in parts {
                let range = if proxy { &part.outline } else { &part.full };
                let start = range.start as usize;
                for t in indices[cursor..start].as_chunks::<3>().0 {
                    append(t[0], t);
                }
                cursor = range.end as usize;
                if cursor > start {
                    append(part.root, &indices[start..cursor]);
                }
            }
            for t in indices[cursor..].as_chunks::<3>().0 {
                append(t[0], t);
            }
        };
        let mut ends = vec![0; GRID * 2 * 8];
        visit(&mut |i, triangles| ends[i] += triangles.len());
        let mut end = 0;
        for offset in &mut ends {
            let n = *offset;
            *offset = end;
            end += n;
        }
        let mut idx = vec![0; end];
        visit(&mut |i, triangles| {
            let to = ends[i] + triangles.len();
            idx[ends[i]..to].copy_from_slice(triangles);
            ends[i] = to;
        });
        drop(indices);
        let mut ranges = vec![];
        let mut previous = 0;
        for (i, end) in ends.into_iter().enumerate() {
            let start = previous;
            previous = end;
            if start == end {
                continue;
            }
            let (mut lo, mut hi) = (V::splat(1e4), V::splat(-1e4));
            for &i in &idx[start..end] {
                let p = verts[i as usize].pos();
                lo = lo.min(p);
                hi = hi.max(p);
            }
            // Ballistic launch, spreading spray and the fan of a
            // returning splash all displace the water's rest positions.
            let fixed = i < 8 * GRID;
            let margin = match subject {
                Subject::Flow if !fixed => 1.67,
                _ if fixed => 0.14,
                _ => 0.187 + 0.175 * smooth(4., 13., hi.y),
            };
            ranges.push(Cell {
                fixed,
                center: (lo + hi) * 0.5,
                radius: (hi - lo) * 0.5 + V::splat(margin),
                indices: start as u32..end as u32,
            });
        }
        let upload = |contents: &[u8], usage| {
            device.create_buffer_init(&util::BufferInitDescriptor {
                label: None,
                contents,
                usage,
            })
        };
        let ib = upload(bytemuck::cast_slice(&idx), BufferUsages::INDEX);
        Self { ib, ranges }
    }
    fn draw(&self, pass: &mut RenderPass, vp: Mat4, view: View) {
        pass.set_index_buffer(self.ib.slice(..), IndexFormat::Uint32);
        let [x, y, z, w] = vp.transpose().to_cols_array_2d().map(Vec4::from_array);
        let planes = [w + x, w - x, w + y, w - y, z, w - z];
        let mut run = 0..0;
        for Cell {
            center: c,
            radius: r,
            indices: range,
            fixed,
        } in &self.ranges
        {
            let skip = match view {
                View::Mirror(y) if y.abs() <= 0.087 => false,
                View::Mirror(y) if y < 0. => c.y - r.y > 0.02,
                View::Mirror(_) => c.y + r.y < -0.02,
                View::Dome => c.y + r.y < -0.23,
                View::Fixed => !fixed,
                View::Mobile => *fixed,
                View::Camera(_) | View::Solid => false,
            };
            if skip {
                continue;
            }
            // Refraction raises the image of submerged vertices toward
            // the water plane. Include that interval in frustum tests.
            let mut center = *c;
            let mut radius = *r;
            if let View::Camera(eye) = view {
                if eye.y < -0.23 && c.y - r.y > 0.28 {
                    continue;
                }
                if eye.y > 0.04 && c.y + r.y < 0. {
                    let lift = -(c.y + r.y) * 0.5;
                    center.y += lift;
                    radius.y += lift;
                }
            }
            if planes
                .iter()
                .any(|p| p.dot(center.extend(1.)) + p.truncate().abs().dot(radius) < 0.)
            {
                continue;
            }
            if range.start != run.end {
                if !run.is_empty() {
                    pass.draw_indexed(run.clone(), 0, 0..1);
                }
                run.start = range.start;
            }
            run.end = range.end;
        }
        if !run.is_empty() {
            pass.draw_indexed(run.clone(), 0, 0..1);
        }
    }
}

fn target(d: &Device, w: u32, h: u32, format: Format) -> TextureView {
    attachments(d, w, h, format, 1).create_view(&Default::default())
}
fn attachments(d: &Device, w: u32, h: u32, format: Format, layers: u32) -> Texture {
    d.create_texture(&TextureDescriptor {
        label: None,
        size: Extent3d {
            width: w,
            height: h,
            depth_or_array_layers: layers,
        },
        mip_level_count: 1,
        sample_count: 1,
        dimension: TextureDimension::D2,
        format,
        usage: TextureUsages::RENDER_ATTACHMENT | TextureUsages::TEXTURE_BINDING,
        view_formats: &[],
        texture_binding_view_dimension: None,
    })
}
fn shader(d: &Device, code: &[&str]) -> ShaderModule {
    d.create_shader_module(ShaderModuleDescriptor {
        label: None,
        source: ShaderSource::Wgsl(code.join("\n").into()),
    })
}
fn group(d: &Device, layout: &BindGroupLayout, resources: &[BindingResource]) -> BindGroup {
    let entries = resources
        .iter()
        .enumerate()
        .map(|(i, r)| BindGroupEntry {
            binding: i as u32,
            resource: r.clone(),
        })
        .collect::<Vec<_>>();
    d.create_bind_group(&BindGroupDescriptor {
        label: None,
        layout,
        entries: &entries,
    })
}
fn layout(d: &Device, visibility: ShaderStages, kinds: &[BindingType]) -> BindGroupLayout {
    let entries = kinds
        .iter()
        .enumerate()
        .map(|(i, r)| BindGroupLayoutEntry {
            binding: i as u32,
            visibility,
            ty: *r,
            count: None,
        })
        .collect::<Vec<_>>();
    d.create_bind_group_layout(&BindGroupLayoutDescriptor {
        label: None,
        entries: &entries,
    })
}
fn generate_cache(d: &Device, q: &Queue) -> TextureView {
    const MATERIALS: u32 = 15;
    const GRADIENTS: u32 = 5;
    let texture = d.create_texture(&TextureDescriptor {
        label: Some("Procedural material cache"),
        size: Extent3d {
            width: 1024,
            height: 1024,
            depth_or_array_layers: MATERIALS + GRADIENTS,
        },
        mip_level_count: 11,
        sample_count: 1,
        dimension: TextureDimension::D2,
        format: Format::Rgba8Unorm,
        usage: TextureUsages::STORAGE_BINDING | TextureUsages::TEXTURE_BINDING,
        view_formats: &[],
        texture_binding_view_dimension: None,
    });
    let compile = |code: &str| {
        d.create_compute_pipeline(&ComputePipelineDescriptor {
            label: None,
            layout: None,
            module: &shader(d, &[code]),
            entry_point: Some("main"),
            compilation_options: Default::default(),
            cache: None,
        })
    };
    let cache = compile(CACHE);
    let slope = compile(include_str!("../shaders/gradients.wgsl"));
    let mip = compile(include_str!("../shaders/mip.wgsl"));
    let mut enc = d.create_command_encoder(&Default::default());
    let view = |n, first, layers| {
        texture.create_view(&TextureViewDescriptor {
            base_mip_level: n,
            mip_level_count: Some(1),
            base_array_layer: first,
            array_layer_count: Some(layers),
            ..Default::default()
        })
    };
    let mut run = |pipe: &ComputePipeline,
                   dst: TextureView,
                   src: Option<TextureView>,
                   n: u32,
                   layers: u32| {
        let mut resources = vec![BindingResource::TextureView(&dst)];
        if let Some(ref input) = src {
            resources.push(BindingResource::TextureView(input));
        }
        let bind = group(d, &pipe.get_bind_group_layout(0), &resources);
        let mut pass = enc.begin_compute_pass(&Default::default());
        pass.set_pipeline(pipe);
        pass.set_bind_group(0, &bind, &[]);
        pass.dispatch_workgroups((128u32 >> n).max(1), (128u32 >> n).max(1), layers);
    };
    run(&cache, view(0, 0, MATERIALS), None, 0, MATERIALS);
    // Filter the height fields first. Derive a new surface gradient
    // at the footprint of each level so small facets retain their relief.
    for n in 0..11 {
        if n != 0 {
            run(
                &mip,
                view(n, 0, MATERIALS),
                Some(view(n - 1, 0, MATERIALS)),
                n,
                MATERIALS,
            );
        }
        run(
            &slope,
            view(n, MATERIALS, GRADIENTS),
            Some(view(n, 0, MATERIALS)),
            n,
            GRADIENTS,
        );
    }
    q.submit([enc.finish()]);
    texture.create_view(&Default::default())
}

fn mineral_volume(d: &Device, q: &Queue) -> TextureView {
    const SIZE: u32 = 128;
    const LEVELS: u32 = SIZE.ilog2() + 1;
    let block = d.create_texture(&TextureDescriptor {
        label: Some("Carbonate sample"),
        size: Extent3d {
            width: SIZE,
            height: SIZE,
            depth_or_array_layers: SIZE,
        },
        mip_level_count: LEVELS,
        sample_count: 1,
        dimension: TextureDimension::D3,
        format: Format::Rgba8Unorm,
        usage: TextureUsages::STORAGE_BINDING | TextureUsages::TEXTURE_BINDING,
        view_formats: &[],
        texture_binding_view_dimension: None,
    });
    let module = shader(d, &[include_str!("../shaders/minerals.wgsl")]);
    let stage = |name| {
        d.create_compute_pipeline(&ComputePipelineDescriptor {
            label: Some(name),
            layout: None,
            module: &module,
            entry_point: Some(name),
            compilation_options: Default::default(),
            cache: None,
        })
    };
    let grow = stage("minerals");
    let reduce = stage("reduce");
    let mut enc = d.create_command_encoder(&Default::default());
    let mut prev = None;
    for level in 0..LEVELS {
        let next = block.create_view(&TextureViewDescriptor {
            base_mip_level: level,
            mip_level_count: Some(1),
            ..Default::default()
        });
        let mut views = vec![BindingResource::TextureView(&next)];
        let pipe = if let Some(ref finest) = prev {
            views.push(BindingResource::TextureView(finest));
            &reduce
        } else {
            &grow
        };
        let bind = group(d, &pipe.get_bind_group_layout(0), &views);
        let mut pass = enc.begin_compute_pass(&Default::default());
        pass.set_pipeline(pipe);
        pass.set_bind_group(0, &bind, &[]);
        let n = (SIZE >> level).div_ceil(4);
        pass.dispatch_workgroups(n, n, n);
        prev = Some(next);
    }
    q.submit([enc.finish()]);
    block.create_view(&Default::default())
}

fn generate_eddies(d: &Device, q: &Queue) -> TextureView {
    let field = d
        .create_texture(&TextureDescriptor {
            label: Some("Turbulent volume"),
            size: Extent3d {
                width: 96,
                height: 96,
                depth_or_array_layers: 96,
            },
            mip_level_count: 1,
            sample_count: 1,
            dimension: TextureDimension::D3,
            format: Format::Rgba8Unorm,
            usage: TextureUsages::STORAGE_BINDING | TextureUsages::TEXTURE_BINDING,
            view_formats: &[],
            texture_binding_view_dimension: None,
        })
        .create_view(&Default::default());
    let pipeline = d.create_compute_pipeline(&ComputePipelineDescriptor {
        label: Some("Eddies"),
        layout: None,
        module: &shader(d, &[include_str!("../shaders/eddies.wgsl")]),
        entry_point: Some("main"),
        compilation_options: Default::default(),
        cache: None,
    });
    let bind = group(
        d,
        &pipeline.get_bind_group_layout(0),
        &[BindingResource::TextureView(&field)],
    );
    let mut enc = d.create_command_encoder(&Default::default());
    {
        let mut pass = enc.begin_compute_pass(&Default::default());
        pass.set_pipeline(&pipeline);
        pass.set_bind_group(0, &bind, &[]);
        pass.dispatch_workgroups(24, 24, 24);
    }
    q.submit([enc.finish()]);
    field
}

struct WaterInputs<'a> {
    uniform: &'a Buffer,
    cache: &'a TextureView,
    tile: &'a Sampler,
    clamp: &'a Sampler,
    current: &'a TextureView,
}
impl<'a> WaterInputs<'a> {
    fn entries(&self) -> [BindGroupEntry<'a>; 4] {
        [
            BindGroupEntry {
                binding: 0,
                resource: BindingResource::TextureView(self.cache),
            },
            BindGroupEntry {
                binding: 1,
                resource: BindingResource::Sampler(self.tile),
            },
            BindGroupEntry {
                binding: 5,
                resource: BindingResource::Sampler(self.clamp),
            },
            BindGroupEntry {
                binding: 10,
                resource: BindingResource::TextureView(self.current),
            },
        ]
    }
}
struct Programs {
    shadow: RenderPipeline,
    shadow_leaves: RenderPipeline,
    ground: RenderPipeline,
    opening: RenderPipeline,
    geology: RenderPipeline,
    mirror_ground: RenderPipeline,
    leaves: RenderPipeline,
    whorls: RenderPipeline,
    drift: RenderPipeline,
    mirror_leaves: RenderPipeline,
    sky: RenderPipeline,
    spray: RenderPipeline,
    bubbles: RenderPipeline,
    aeration: RenderPipeline,
    water: RenderPipeline,
    curtain: RenderPipeline,
    mirror_fall: RenderPipeline,
    mirror_spray: RenderPipeline,
    rays: RenderPipeline,
    mist: RenderPipeline,
    continuous: RenderPipeline,
    dispersed: RenderPipeline,
    compose: RenderPipeline,
    resolve: RenderPipeline,
    drops: RenderPipeline,
    finish: RenderPipeline,
    #[cfg(not(target_arch = "wasm32"))]
    finish_hdr: RenderPipeline,
    #[cfg(not(target_arch = "wasm32"))]
    finish_filmic: RenderPipeline,
    #[cfg(not(target_arch = "wasm32"))]
    lucia_layout: BindGroupLayout,
    screen: BindGroupLayout,
}
impl Programs {
    fn new(
        d: &Device,
        global: &BindGroupLayout,
        samples: &BindGroupLayout,
        spray: &BindGroupLayout,
        format: Format,
    ) -> Self {
        let t = sampled(false, false);
        let meter = BindingType::Buffer {
            ty: BufferBindingType::Uniform,
            has_dynamic_offset: false,
            min_binding_size: None,
        };
        let screen = layout(
            d,
            ShaderStages::FRAGMENT,
            &[
                t,
                sampled(true, false),
                t,
                t,
                t,
                t,
                sampled(false, true),
                t,
                meter,
                t,
            ],
        );
        let scene = shader(d, &[COMMON, ENV, WAVES, FLOATING, SCENE]);
        let particle = shader(
            d,
            &[
                COMMON,
                ENV,
                WAVES,
                GAS,
                SHEET,
                RIVER,
                FLIGHT,
                include_str!("../shaders/drops.wgsl"),
            ],
        );
        let water = shader(d, &[COMMON, ENV, WAVES, FLOATING, SHEET, RIVER, WATER]);
        let compose = shader(
            d,
            &[
                COMMON,
                ENV,
                WAVES,
                FLOATING,
                GAS,
                SHEET,
                include_str!("../shaders/spray.wgsl"),
                include_str!("../shaders/cliff.wgsl"),
                RIVER,
                COMPOSE,
            ],
        );
        let post = shader(d, &[COMMON, ENV, WAVES, SHEET, POST]);
        #[cfg(not(target_arch = "wasm32"))]
        let lucia_post_src = build_lucia_post_source();
        #[cfg(not(target_arch = "wasm32"))]
        let lucia_post = shader(d, &[COMMON, ENV, WAVES, SHEET, &lucia_post_src]);
        #[cfg(not(target_arch = "wasm32"))]
        let lucia_layout = layout(
            d,
            ShaderStages::FRAGMENT,
            &[BindingType::Buffer {
                ty: BufferBindingType::Uniform,
                has_dynamic_offset: false,
                min_binding_size: None,
            }],
        );
        let make = |module: &ShaderModule,
                    vert: &str,
                    frag: &str,
                    mesh: bool,
                    depth: bool,
                    format: Format,
                    screen_pass: bool,
                    blend: Option<BlendState>| {
            let mut groups = vec![Some(global)];
            if matches!(
                frag,
                "filaments"
                    | "mist"
                    | "composite"
                    | "continuous"
                    | "dispersed"
                    | "jetVolume"
                    | "mirroredFall"
                    | "mirroredSpray"
            ) {
                groups.push(Some(spray));
            } else if !frag.is_empty() {
                groups.push(Some(samples));
            }
            if screen_pass {
                groups.push(Some(&screen))
            }
            let layout = d.create_pipeline_layout(&PipelineLayoutDescriptor {
                label: Some(vert),
                bind_group_layouts: &groups,
                immediate_size: 0,
            });
            let attrs = vertex_attr_array![0=>Float32x3,1=>Snorm8x4,2=>Unorm8x4,3=>Unorm16x2];
            let keys = vertex_attr_array![0=>Uint32];
            let buffers = [Some(if vert == "sorted" {
                VertexBufferLayout {
                    array_stride: 4,
                    step_mode: VertexStepMode::Instance,
                    attributes: &keys,
                }
            } else {
                VertexBufferLayout {
                    array_stride: std::mem::size_of::<Vertex>() as u64,
                    step_mode: if matches!(vert, "drift" | "shoot") {
                        VertexStepMode::Instance
                    } else {
                        VertexStepMode::Vertex
                    },
                    attributes: &attrs,
                }
            })];
            let color = Some(ColorTargetState {
                format,
                blend,
                write_mask: ColorWrites::ALL,
            });
            let mut targets = [color.clone(), color.clone(), color.clone(), color];
            // Preserve the dry depth in the first attachment. The second
            // accumulates particle displacements and coverage in draw order.
            if frag == "mist" {
                targets[1].as_mut().unwrap().blend = Some(BlendState::ALPHA_BLENDING);
            }
            if frag == "temporal" {
                targets[1].as_mut().unwrap().format = Format::R16Float;
            }
            let n = match frag {
                "filaments" | "terrain" | "botany" | "opening" | "moss" => 4,
                "composite" | "mist" | "curtain" | "volume" | "continuous" | "temporal" => 2,
                _ => 1,
            };
            d.create_render_pipeline(&RenderPipelineDescriptor {
                label: Some(frag),
                layout: Some(&layout),
                vertex: VertexState {
                    module,
                    entry_point: Some(vert),
                    buffers: if mesh { &buffers } else { &[] },
                    compilation_options: Default::default(),
                },
                fragment: if frag.is_empty() {
                    None
                } else {
                    Some(FragmentState {
                        module,
                        entry_point: Some(frag),
                        compilation_options: Default::default(),
                        targets: &targets[..n],
                    })
                },
                primitive: PrimitiveState::default(),
                depth_stencil: depth.then_some(DepthStencilState {
                    format: DEPTH,
                    depth_write_enabled: Some(blend.is_none()),
                    depth_compare: Some(CompareFunction::LessEqual),
                    stencil: Default::default(),
                    bias: if frag.is_empty() {
                        DepthBiasState {
                            constant: 2,
                            slope_scale: 1.55,
                            clamp: 0.,
                        }
                    } else {
                        Default::default()
                    },
                }),
                multisample: Default::default(),
                multiview_mask: None,
                cache: None,
            })
        };
        let add = BlendComponent {
            src_factor: BlendFactor::One,
            dst_factor: BlendFactor::One,
            operation: BlendOperation::Add,
        };
        let drops = BlendState {
            color: BlendState::ALPHA_BLENDING.color,
            // Preserve the combined linear depth for reprojection.
            alpha: BlendComponent {
                src_factor: BlendFactor::Zero,
                dst_factor: BlendFactor::One,
                operation: BlendOperation::Add,
            },
        };
        Self {
            shadow: make(&scene, "shadow", "", true, true, HDR, false, None),
            shadow_leaves: make(&scene, "shadowLeaves", "", true, true, HDR, false, None),
            ground: make(&scene, "solid", "terrain", true, true, HDR, false, None),
            opening: make(
                &scene,
                "fullscreen",
                "opening",
                false,
                true,
                HDR,
                false,
                None,
            ),
            geology: make(
                &scene,
                "fullscreen",
                "geology",
                false,
                false,
                HDR,
                true,
                None,
            ),
            mirror_ground: make(
                &scene,
                "solid",
                "mirroredTerrain",
                true,
                true,
                HDR,
                false,
                None,
            ),
            leaves: make(&scene, "geometry", "botany", true, true, HDR, false, None),
            whorls: make(&scene, "shoot", "moss", true, true, HDR, false, None),
            drift: make(&scene, "drift", "botany", true, true, HDR, false, None),
            mirror_leaves: make(
                &scene,
                "geometry",
                "mirroredBotany",
                true,
                true,
                HDR,
                false,
                None,
            ),
            sky: make(&scene, "fullscreen", "sky", false, true, HDR, false, None),
            water: make(&water, "flow", "surface", true, true, HDR, true, None),
            curtain: make(&water, "flow", "curtain", true, true, HDR, true, None),
            mirror_fall: make(&water, "flow", "mirroredFall", true, true, HDR, false, None),
            mirror_spray: make(
                &water,
                "flow",
                "mirroredSpray",
                true,
                true,
                HDR,
                false,
                Some(drops),
            ),
            spray: make(
                &particle,
                "particle",
                "mist",
                false,
                false,
                HDR,
                true,
                Some(drops),
            ),
            bubbles: make(
                &particle,
                "sorted",
                "mist",
                true,
                false,
                HDR,
                true,
                Some(drops),
            ),
            aeration: make(
                &water,
                "flow",
                "filaments",
                true,
                false,
                HDR,
                true,
                Some(BlendState {
                    color: add,
                    alpha: add,
                }),
            ),
            rays: make(
                &compose,
                "fullscreen",
                "volume",
                false,
                false,
                HDR,
                true,
                None,
            ),
            mist: make(
                &compose,
                "fullscreen",
                "jetVolume",
                false,
                false,
                HDR,
                true,
                None,
            ),
            continuous: make(
                &compose,
                "fullscreen",
                "continuous",
                false,
                false,
                HDR,
                true,
                None,
            ),
            dispersed: make(
                &compose,
                "fullscreen",
                "dispersed",
                false,
                false,
                HDR,
                true,
                None,
            ),
            compose: make(
                &compose,
                "fullscreen",
                "composite",
                false,
                false,
                HDR,
                true,
                None,
            ),
            resolve: make(
                &post,
                "fullscreen",
                "temporal",
                false,
                false,
                HDR,
                true,
                None,
            ),
            drops: make(
                &post,
                "bead",
                "cap",
                true,
                false,
                HDR,
                false,
                Some(BlendState {
                    color: add,
                    alpha: add,
                }),
            ),
            finish: make(
                &post,
                "fullscreen",
                "lens",
                false,
                false,
                format,
                true,
                None,
            ),
            #[cfg(not(target_arch = "wasm32"))]
            finish_hdr: {
                let pipe_layout = d.create_pipeline_layout(&PipelineLayoutDescriptor {
                    label: Some("Lucia HDR Lens"),
                    bind_group_layouts: &[Some(global), Some(samples), Some(&screen), Some(&lucia_layout)],
                    immediate_size: 0,
                });
                d.create_render_pipeline(&RenderPipelineDescriptor {
                    label: Some("lensHdr"),
                    layout: Some(&pipe_layout),
                    vertex: VertexState {
                        module: &lucia_post,
                        entry_point: Some("fullscreen"),
                        buffers: &[],
                        compilation_options: Default::default(),
                    },
                    fragment: Some(FragmentState {
                        module: &lucia_post,
                        entry_point: Some("lensHdr"),
                        compilation_options: Default::default(),
                        targets: &[
                            Some(ColorTargetState {
                                format: HDR,
                                blend: None,
                                write_mask: ColorWrites::ALL,
                            }),
                            Some(ColorTargetState {
                                format: Format::R32Float,
                                blend: None,
                                write_mask: ColorWrites::ALL,
                            }),
                        ],
                    }),
                    primitive: PrimitiveState::default(),
                    depth_stencil: None,
                    multisample: Default::default(),
                    multiview_mask: None,
                    cache: None,
                })
            },
            #[cfg(not(target_arch = "wasm32"))]
            finish_filmic: {
                let pipe_layout = d.create_pipeline_layout(&PipelineLayoutDescriptor {
                    label: Some("Lucia Filmic Lens"),
                    bind_group_layouts: &[Some(global), Some(samples), Some(&screen), Some(&lucia_layout)],
                    immediate_size: 0,
                });
                d.create_render_pipeline(&RenderPipelineDescriptor {
                    label: Some("lensFilmic"),
                    layout: Some(&pipe_layout),
                    vertex: VertexState {
                        module: &lucia_post,
                        entry_point: Some("fullscreen"),
                        buffers: &[],
                        compilation_options: Default::default(),
                    },
                    fragment: Some(FragmentState {
                        module: &lucia_post,
                        entry_point: Some("lensFilmic"),
                        compilation_options: Default::default(),
                        targets: &[
                            Some(ColorTargetState {
                                format: HDR,
                                blend: None,
                                write_mask: ColorWrites::ALL,
                            }),
                            Some(ColorTargetState {
                                format: Format::R32Float,
                                blend: None,
                                write_mask: ColorWrites::ALL,
                            }),
                        ],
                    }),
                    primitive: PrimitiveState::default(),
                    depth_stencil: None,
                    multisample: Default::default(),
                    multiview_mask: None,
                    cache: None,
                })
            },
            #[cfg(not(target_arch = "wasm32"))]
            lucia_layout,
            screen,
        }
    }
}
fn sampled(depth: bool, array: bool) -> BindingType {
    BindingType::Texture {
        sample_type: if depth {
            TextureSampleType::Depth
        } else {
            TextureSampleType::Float { filterable: true }
        },
        view_dimension: if array {
            TextureViewDimension::D2Array
        } else {
            TextureViewDimension::D2
        },
        multisampled: false,
    }
}
struct Frames {
    size: [u32; 2],
    scene: TextureView,
    depth: TextureView,
    reflection: TextureView,
    reflect_depth: TextureView,
    canopy: TextureView,
    canopy_depth: TextureView,
    displacement: TextureView,
    layers: [TextureView; 7],
    water_depth: TextureView,
    jets: TextureView,
    transport: TextureView,
    rays: TextureView,
    extinction: TextureView,
    mist: TextureView,
    behind: TextureView,
    composed: TextureView,
    particles: TextureView,
    history: [TextureView; 2],
    coverage: [TextureView; 2],
    visible: BindGroup,
    opaque: BindGroup,
    volume: BindGroup,
    scattering: BindGroup,
    background: BindGroup,
    refraction: BindGroup,
    mix: BindGroup,
    droplets: BindGroup,
    taa: [BindGroup; 2],
    lens: [BindGroup; 2],
    metering: BindGroup,
}
impl Frames {
    fn new(
        d: &Device,
        w: u32,
        h: u32,
        out_w: u32,
        out_h: u32,
        screen: &BindGroupLayout,
        meter: &meter::Meter,
        wash: &wash::Wash,
    ) -> Self {
        let color = || target(d, w, h, HDR);
        let scene = color();
        let displacement = color();
        let depth = target(d, w, h, DEPTH);
        let reflection = target(d, w, h, HDR);
        let reflect_depth = target(d, w, h, DEPTH);
        let side = (h * 2).clamp(720, 2432);
        let canopy = target(d, side, side, HDR);
        let canopy_depth = target(d, side, side, DEPTH);
        // Pool, jet, dispersed normals, refracted drop radiance,
        // jet coordinates, resolved spray, and the light below the foam.
        let interfaces = attachments(d, w, h, HDR, 7);
        let interface = interfaces.create_view(&Default::default());
        let continuous = interfaces.create_view(&TextureViewDescriptor {
            dimension: Some(TextureViewDimension::D2Array),
            array_layer_count: Some(2),
            ..Default::default()
        });
        let liquid = interfaces.create_view(&TextureViewDescriptor {
            dimension: Some(TextureViewDimension::D2Array),
            array_layer_count: Some(5),
            ..Default::default()
        });
        let films = interfaces.create_view(&TextureViewDescriptor {
            dimension: Some(TextureViewDimension::D2Array),
            array_layer_count: Some(4),
            ..Default::default()
        });
        let layers = std::array::from_fn(|layer| {
            interfaces.create_view(&TextureViewDescriptor {
                dimension: Some(TextureViewDimension::D2),
                base_array_layer: layer as u32,
                array_layer_count: Some(1),
                ..Default::default()
            })
        });
        let water_depth = target(d, w, h, Format::Depth32Float);
        let jets = color();
        let transport = color();
        let rays = target(d, w / 2, h / 2, HDR);
        let extinction = target(d, w / 2, h / 2, HDR);
        let mist = target(d, w / 2, h / 2, HDR);
        let behind = color();
        let composed = color();
        let particles = color();
        let history = std::array::from_fn(|_| target(d, out_w, out_h, HDR));
        let coverage = std::array::from_fn(|_| target(d, out_w, out_h, Format::R16Float));
        let with_motion = |source: &TextureView,
                           aux: &TextureView,
                           r: &TextureView,
                           c: &TextureView,
                           h: &TextureView,
                           water: &TextureView,
                           upward: &TextureView,
                           cov: &TextureView| {
            let mut resources = [source, &depth, aux, r, c, h, water, upward]
                .map(BindingResource::TextureView)
                .to_vec();
            resources.push(meter.value.as_entire_binding());
            resources.push(BindingResource::TextureView(cov));
            group(d, screen, &resources)
        };
        let inputs = |source, aux, r, c, h, water| {
            with_motion(source, aux, r, c, h, water, &canopy, &coverage[0])
        };
        let bind = |r, c, h| inputs(&scene, &reflection, r, c, h, &interface);
        // Avoid a read/write hazard while the surfaces are being written.
        let dummy = jets.texture().create_view(&TextureViewDescriptor {
            dimension: Some(TextureViewDimension::D2Array),
            ..Default::default()
        });
        // Reuse three later colour buffers for the normal, pigment
        // and bark displacement. Motion survives through the resolve.
        let visible = {
            let mut resources = [
                &composed, &depth, &jets, &behind, &jets, &jets, &dummy, &jets,
            ]
            .map(BindingResource::TextureView)
            .to_vec();
            resources.push(meter.value.as_entire_binding());
            resources.push(BindingResource::TextureView(&coverage[0]));
            group(d, screen, &resources)
        };
        Self {
            size: [w, h],
            visible,
            opaque: inputs(&scene, &reflection, &scene, &scene, &scene, &dummy),
            metering: meter.input(d, &composed),
            volume: inputs(&scene, &reflection, &scene, &scene, &scene, &continuous),
            scattering: bind(&scene, &jets, &scene),
            background: inputs(&scene, &reflection, &rays, &jets, &mist, &liquid),
            // Once the continuous water surfaces have been shaded,
            // pass their colour and depth to the dispersed phase.
            refraction: inputs(&scene, &behind, &rays, &jets, &mist, &films),
            // The last composite reads the optical depth of the air through
            // the slot that held the opaque background. Drops need the
            // opaque surface again for refraction.
            mix: inputs(&extinction, &behind, &rays, &jets, &mist, &interface),
            droplets: inputs(&scene, &behind, &rays, &jets, &mist, &interface),
            // The opaque scene and reflection are already in the colour
            // buffer. Use their slots for the motion of the dispersed
            // particles and the velocity moments of the jet, respectively.
            taa: std::array::from_fn(|i| {
                with_motion(
                    &particles,
                    &transport,
                    &jets,
                    &composed,
                    &history[1 - i],
                    &interface,
                    &displacement,
                    &coverage[1 - i],
                )
            }),
            lens: std::array::from_fn(|i| {
                with_motion(
                    &scene,
                    &reflection,
                    &jets,
                    &wash.surface,
                    &history[i],
                    &interface,
                    &canopy,
                    &coverage[i],
                )
            }),
            scene,
            depth,
            reflection,
            reflect_depth,
            canopy,
            canopy_depth,
            displacement,
            layers,
            water_depth,
            jets,
            transport,
            mist,
            behind,
            rays,
            extinction,
            composed,
            particles,
            history,
            coverage,
        }
    }
}

struct Reflection {
    projection: Mat4,
    eye: V,
    yaw: f32,
    pitch: f32,
    frame: usize,
    time: f32,
}

impl Reflection {
    fn covers(&self, c: &Camera, frame: usize, time: f32) -> bool {
        // A wider frustum leaves a guard band for slopes and camera
        // motion. Tighten the tolerance near the meniscus and redraw
        // whenever the set of visible media changes.
        let delta = c.eye - self.eye;
        let nearby = c.eye.y.abs() < 0.26;
        let mirror_side = |y: f32| {
            if y.abs() <= 0.087 {
                0
            } else if y > 0. {
                1
            } else {
                -1
            }
        };
        frame > self.frame
            && frame - self.frame < 3
            && (time - self.time).abs() <= 0.045
            && (c.yaw - self.yaw).abs() < 0.052
            && (c.pitch - self.pitch).abs() < 0.047
            && delta.length_squared() < if nearby { 0.0004 } else { 0.003 }
            && mirror_side(self.eye.y) == mirror_side(c.eye.y)
    }
}

pub struct Renderer {
    d: Device,
    q: Queue,
    #[cfg(target_arch = "wasm32")]
    surface: Surface<'static>,
    #[cfg(target_arch = "wasm32")]
    config: SurfaceConfiguration,
    #[cfg(not(target_arch = "wasm32"))]
    config: OffscreenConfig,
    #[cfg(not(target_arch = "wasm32"))]
    output_ring: Vec<OutputSlot>,
    #[cfg(not(target_arch = "wasm32"))]
    ring_index: usize,
    #[cfg(not(target_arch = "wasm32"))]
    preview_tex: Texture,
    #[cfg(not(target_arch = "wasm32"))]
    preview_view: TextureView,
    #[cfg(not(target_arch = "wasm32"))]
    lucia_params_buf: Buffer,
    #[cfg(not(target_arch = "wasm32"))]
    lucia_params_bg: BindGroup,
    #[cfg(not(target_arch = "wasm32"))]
    last_render_has_preview: bool,
    global: [(Buffer, BindGroup); 11],
    wind: wind::Wind,
    wind_time: f32,
    prior_eye: Vec4,
    samples: BindGroup,
    minerals: BindGroup,
    gas: BindGroup,
    river_light: BindGroup,
    seep_sites: u32,
    sun: TextureView,
    fixed_sun: TextureView,
    sky: [TextureView; 7],
    program: Programs,
    bake: Option<LightBake>,
    focus: LightFocus,
    opacity: opacity::Opacity,
    meter: meter::Meter,
    wash: wash::Wash,
    stream: stream::Stream,
    plunge: plunge::Plunge,
    rings: rings::Rings,
    strikes: strikes::Strikes,
    aeration: aeration::Aeration,
    jumps: jumps::Jumps,
    order: order::BubbleOrder,
    bubble_light: bubble_light::BubbleLight,
    frames: Frames,
    pending: Arc<AtomicU32>,
    latency: Arc<AtomicU32>,
    ground: [Batch; 2],
    leaves: [Batch; crate::LEAF_BATCHES],
    moss: moss::Cushions,
    water: Batch,
    curtain: Batch,
    jets: Batch,
    port: crate::lens::Port,
    drops: Vec<Vertex>,
    film: Buffer,
    litter: Buffer,
    time: f32,
    pending_dt: f32,
    frame: usize,
    prev: Mat4,
    last_dome: Option<(usize, V)>,
    reflection: Option<Reflection>,
}
impl Renderer {
    #[cfg(target_arch = "wasm32")]
    pub async fn new(
        canvas: HtmlCanvasElement,
        ground: [Mesh; 2],
        leaves: [Mesh; crate::LEAF_BATCHES],
        exposure: &[u8],
        ground_cover: &[u8],
        channel: &[u8],
        stone: &crate::geology::Stone,
        progress: impl AsyncFn(u8, &'static str),
    ) -> Result<Self, JsValue> {
        let instance = Instance::default();
        let w = canvas.width().max(8);
        let h = canvas.height().max(8);
        let surface = instance
            .create_surface(SurfaceTarget::Canvas(canvas))
            .map_err(|e| e.to_string())?;
        let adapter = instance
            .request_adapter(&RequestAdapterOptions {
                power_preference: PowerPreference::HighPerformance,
                compatible_surface: Some(&surface),
                ..Default::default()
            })
            .await
            .map_err(|e| e.to_string())?;
        let (d, q) = adapter
            .request_device(&DeviceDescriptor::default())
            .await
            .map_err(|e| e.to_string())?;
        let mut config = surface
            .get_default_config(&adapter, w, h)
            .ok_or("Canvas unavailable")?;
        config.format = config.format.remove_srgb_suffix();
        surface.configure(&d, &config);
        Self::from_device(d, q, surface, config, ground, leaves, exposure, ground_cover, channel, stone, progress)
            .await
            .map_err(JsValue::from)
    }

    #[cfg(not(target_arch = "wasm32"))]
    pub fn new_offscreen(
        w: u32,
        h: u32,
        ground: [Mesh; 2],
        leaves: [Mesh; crate::LEAF_BATCHES],
        exposure: &[u8],
        ground_cover: &[u8],
        channel: &[u8],
        stone: &crate::geology::Stone,
        progress: &mut dyn FnMut(u8, &'static str),
    ) -> Result<Self, String> {
        let w = w.max(8);
        let h = h.max(8);
        let instance = Instance::default();
        let adapter = crate::block_on(instance.request_adapter(&RequestAdapterOptions {
            power_preference: PowerPreference::HighPerformance,
            compatible_surface: None,
            force_fallback_adapter: false,
            apply_limit_buckets: false,
        }))
        .map_err(|e| format!("Failed to request GPU adapter: {e}"))?;
        let (d, q) = crate::block_on(adapter.request_device(&DeviceDescriptor {
            label: Some("Ravine Native Device"),
            required_features: Features::empty(),
            required_limits: adapter.limits(),
            experimental_features: ExperimentalFeatures::disabled(),
            memory_hints: MemoryHints::Performance,
            trace: Trace::Off,
            default_queue: Default::default(),
        }))
        .map_err(|e| format!("Failed to request GPU device: {e}"))?;
        let config = OffscreenConfig {
            width: w,
            height: h,
            format: Format::Rgba8Unorm,
        };
        let progress_cell = std::cell::RefCell::new(progress);
        crate::block_on(Self::from_device(
            d,
            q,
            config,
            ground,
            leaves,
            exposure,
            ground_cover,
            channel,
            stone,
            async |pct, stage| {
                progress_cell.borrow_mut()(pct, stage);
            },
        ))
    }

    async fn from_device(
        d: Device,
        q: Queue,
        #[cfg(target_arch = "wasm32")]
        surface: Surface<'static>,
        #[cfg(target_arch = "wasm32")]
        config: SurfaceConfiguration,
        #[cfg(not(target_arch = "wasm32"))]
        config: OffscreenConfig,
        ground: [Mesh; 2],
        mut leaves: [Mesh; crate::LEAF_BATCHES],
        exposure: &[u8],
        ground_cover: &[u8],
        channel: &[u8],
        stone: &crate::geology::Stone,
        progress: impl AsyncFn(u8, &'static str),
    ) -> Result<Self, String> {
        let w = config.width.max(8);
        let h = config.height.max(8);
        let globals = wind::Wind::layout(&d);
        let buffers: [_; 11] = std::array::from_fn(|_| {
            d.create_buffer_init(&util::BufferInitDescriptor {
                label: None,
                contents: bytemuck::bytes_of(&Globals::default()),
                usage: BufferUsages::UNIFORM | BufferUsages::COPY_DST,
            })
        });
        let wind = wind::Wind::new(&d, &q, &buffers[0], stone, &ground[1]);
        let global = buffers.map(|buf| {
            let bind = wind.bind(&d, &globals, &buf);
            (buf, bind)
        });
        let volume_texture = BindingType::Texture {
            sample_type: TextureSampleType::Float { filterable: true },
            view_dimension: TextureViewDimension::D3,
            multisampled: false,
        };
        let storage = BindingType::Buffer {
            ty: BufferBindingType::Storage { read_only: true },
            has_dynamic_offset: false,
            min_binding_size: None,
        };
        let mut resources = [
            sampled(false, true),
            BindingType::Sampler(SamplerBindingType::Filtering),
            sampled(true, false),
            sampled(true, true),
            BindingType::Sampler(SamplerBindingType::Comparison),
            BindingType::Sampler(SamplerBindingType::Filtering),
            volume_texture,
            volume_texture,
            sampled(false, false),
            sampled(false, false),
            sampled(false, false),
            storage,
            storage,
            storage,
            storage,
            storage,
            storage,
        ];
        let tex = layout(&d, ShaderStages::VERTEX_FRAGMENT, &resources);
        // The spray passes need both volumes, but do not sample the
        // sediment contact sheet. Share that texture slot with the light field.
        resources[8] = volume_texture;
        let wet = layout(&d, ShaderStages::VERTEX_FRAGMENT, &resources);
        let ground_cover = d
            .create_texture_with_data(
                &q,
                &TextureDescriptor {
                    label: Some("Alluvial contact"),
                    size: Extent3d {
                        width: crate::deposits::WIDTH,
                        height: crate::deposits::HEIGHT,
                        depth_or_array_layers: 1,
                    },
                    mip_level_count: 1,
                    sample_count: 1,
                    dimension: TextureDimension::D2,
                    format: Format::R8Unorm,
                    usage: TextureUsages::TEXTURE_BINDING,
                    view_formats: &[],
                    texture_binding_view_dimension: None,
                },
                util::TextureDataOrder::LayerMajor,
                ground_cover,
            )
            .create_view(&Default::default());
        let solar_depth = |usage| {
            d.create_texture(&TextureDescriptor {
                label: Some("Solar visibility"),
                size: Extent3d {
                    width: SHADOW,
                    height: SHADOW,
                    depth_or_array_layers: 1,
                },
                mip_level_count: 1,
                sample_count: 1,
                dimension: TextureDimension::D2,
                format: DEPTH,
                usage: TextureUsages::RENDER_ATTACHMENT | usage,
                view_formats: &[],
                texture_binding_view_dimension: None,
            })
            .create_view(&Default::default())
        };
        let fixed_sun = solar_depth(TextureUsages::COPY_SRC);
        let sun = solar_depth(TextureUsages::COPY_DST | TextureUsages::TEXTURE_BINDING);
        // Share one texture slot between the overhead sky, four canopy
        // openings and diffuse light returned by the exposed sand.
        let vault = d.create_texture(&TextureDescriptor {
            label: Some("Sky visibility"),
            size: Extent3d {
                width: 1792,
                height: 1792,
                depth_or_array_layers: 7,
            },
            mip_level_count: 1,
            sample_count: 1,
            dimension: TextureDimension::D2,
            format: DEPTH,
            usage: TextureUsages::RENDER_ATTACHMENT | TextureUsages::TEXTURE_BINDING,
            view_formats: &[],
            texture_binding_view_dimension: None,
        });
        let atlas = vault.create_view(&Default::default());
        let sky = std::array::from_fn(|layer| {
            vault.create_view(&TextureViewDescriptor {
                dimension: Some(TextureViewDimension::D2),
                base_array_layer: layer as u32,
                array_layer_count: Some(1),
                ..Default::default()
            })
        });
        let cache = generate_cache(&d, &q);
        let eddies = generate_eddies(&d, &q);
        let mineral = mineral_volume(&d, &q);
        let sample = |mode, compare| {
            d.create_sampler(&SamplerDescriptor {
                address_mode_u: mode,
                address_mode_v: mode,
                address_mode_w: mode,
                mag_filter: FilterMode::Linear,
                min_filter: FilterMode::Linear,
                mipmap_filter: MipmapFilterMode::Linear,
                compare,
                ..Default::default()
            })
        };
        let repeat = sample(AddressMode::Repeat, None);
        let clamp = sample(AddressMode::ClampToEdge, None);
        let compare = sample(AddressMode::ClampToEdge, Some(CompareFunction::LessEqual));
        let (bake, probes) = LightBake::new(&d, &q, exposure, &sun, &sky[0], &global[2].0, &clamp);
        let (stream, current) = stream::Stream::new(&d, &q, channel);
        let inputs = WaterInputs {
            uniform: &global[0].0,
            cache: &cache,
            tile: &repeat,
            clamp: &clamp,
            current: &current,
        };
        let (focus, photons) = LightFocus::new(&d, &inputs);
        let plunge = plunge::Plunge::new(&d, &q, &inputs, stone);
        let (aeration, field) =
            aeration::Aeration::new(&d, &q, &inputs, &eddies, &crate::hydraulics::cavity(stone));
        let order = order::BubbleOrder::new(&d, inputs.uniform, &aeration.bubbles);
        let curtain = crate::water::curtain();
        let jets = crate::water::filaments();
        let (opacity, light) = opacity::Opacity::new(&d, &inputs, &curtain, &jets);
        let bubble_light =
            bubble_light::BubbleLight::new(&d, &inputs, &aeration.bubbles, &field, &light);
        let seep_sites = ground[0].seepage.len() as u32;
        let seeps = d.create_buffer_init(&util::BufferInitDescriptor {
            label: Some("Wet cliff overhangs"),
            contents: bytemuck::cast_slice(&ground[0].seepage),
            usage: BufferUsages::STORAGE,
        });
        progress(78, "Preparing the waterfall").await;
        let strikes = strikes::Strikes::new(&d, inputs.uniform, &ground[0]);
        let rings = rings::Rings::new(&d, &q, &inputs, &seeps, &strikes.flights);
        let jumps = jumps::Jumps::new(&d, &inputs);
        let litter = d.create_buffer(&BufferDescriptor {
            label: Some("Drifting litter and contact lines"),
            size: crate::drift::SURFACE_BYTES as u64,
            usage: BufferUsages::VERTEX | BufferUsages::STORAGE | BufferUsages::COPY_DST,
            mapped_at_creation: false,
        });
        let materials = |layout: &BindGroupLayout,
                         volume: &TextureView,
                         field: &TextureView,
                         cover: &TextureView| {
            group(
                &d,
                layout,
                &[
                    BindingResource::TextureView(&cache),
                    BindingResource::Sampler(&repeat),
                    BindingResource::TextureView(&sun),
                    BindingResource::TextureView(&atlas),
                    BindingResource::Sampler(&compare),
                    BindingResource::Sampler(&clamp),
                    BindingResource::TextureView(volume),
                    BindingResource::TextureView(field),
                    BindingResource::TextureView(cover),
                    BindingResource::TextureView(&photons),
                    BindingResource::TextureView(&current),
                    aeration.bubbles.as_entire_binding(),
                    seeps.as_entire_binding(),
                    jumps.drops.as_entire_binding(),
                    strikes.flights.as_entire_binding(),
                    strikes.tree.as_entire_binding(),
                    litter.as_entire_binding(),
                ],
            )
        };
        // No part of the geology pass reads the spray field. Reuse
        // its sampler slot for a solid, mipmapped mineral volume.
        let samples = materials(&tex, &probes, &eddies, &ground_cover);
        let minerals = materials(&tex, &probes, &mineral, &ground_cover);
        let gas = materials(&wet, &field, &eddies, &light);
        // The interface uses the same jet opacity grid as the spray.
        // Exchange its pressure volume for the irradiance probes while
        // tracing light between the riverbed and the surface.
        let river_light = materials(&wet, &probes, &eddies, &light);
        let program = Programs::new(&d, &globals, &tex, &wet, config.format);
        let meter = meter::Meter::new(&d);
        let wash = wash::Wash::new(&d);
        let frames = Frames::new(&d, w, h, config.width, config.height, &program.screen, &meter, &wash);
        #[cfg(not(target_arch = "wasm32"))]
        let output_ring = (0..OUTPUT_RING_SIZE)
            .map(|_| OutputSlot::new(&d, w, h))
            .collect::<Vec<_>>();
        #[cfg(not(target_arch = "wasm32"))]
        let preview_tex = d.create_texture(&TextureDescriptor {
            label: Some("Ravine Preview RGBA8"),
            size: Extent3d {
                width: w,
                height: h,
                depth_or_array_layers: 1,
            },
            mip_level_count: 1,
            sample_count: 1,
            dimension: TextureDimension::D2,
            format: config.format,
            usage: TextureUsages::RENDER_ATTACHMENT | TextureUsages::COPY_SRC,
            view_formats: &[],
            texture_binding_view_dimension: None,
        });
        #[cfg(not(target_arch = "wasm32"))]
        let preview_view = preview_tex.create_view(&Default::default());
        #[cfg(not(target_arch = "wasm32"))]
        let lucia_params_buf = d.create_buffer_init(&util::BufferInitDescriptor {
            label: Some("Ravine Lucia Params"),
            contents: bytemuck::cast_slice(&[1.0f32, 1.0f32, 0.0f32, 0.0f32]),
            usage: BufferUsages::UNIFORM | BufferUsages::COPY_DST,
        });
        #[cfg(not(target_arch = "wasm32"))]
        let lucia_params_bg = group(&d, &program.lucia_layout, &[lucia_params_buf.as_entire_binding()]);
        progress(80, "Uploading the landscape").await;
        let ground = ground.map(|layer| Batch::new(&d, layer, Subject::Terrain));
        progress(85, "Uploading the forest").await;
        let moss = moss::Cushions::new(&d, std::mem::take(&mut leaves[1].shoots));
        let leaves = leaves.map(|layer| Batch::new(&d, layer, Subject::Leaf));
        let water = Batch::new(&d, crate::water::surfaces(), Subject::Flow);
        let curtain = Batch::new(&d, curtain, Subject::Flow);
        let jets = Batch::new(&d, jets, Subject::Flow);
        let film = d.create_buffer(&BufferDescriptor {
            label: Some("Lens port"),
            size: (6 * crate::lens::LIMIT * std::mem::size_of::<Vertex>()) as u64,
            usage: BufferUsages::VERTEX | BufferUsages::COPY_DST,
            mapped_at_creation: false,
        });
        Ok(Self {
            pending: Arc::default(),
            latency: Arc::default(),
            d,
            q,
            #[cfg(target_arch = "wasm32")]
            surface,
            config,
            #[cfg(not(target_arch = "wasm32"))]
            output_ring,
            #[cfg(not(target_arch = "wasm32"))]
            ring_index: 0,
            #[cfg(not(target_arch = "wasm32"))]
            preview_tex,
            #[cfg(not(target_arch = "wasm32"))]
            preview_view,
            #[cfg(not(target_arch = "wasm32"))]
            lucia_params_buf,
            #[cfg(not(target_arch = "wasm32"))]
            lucia_params_bg,
            #[cfg(not(target_arch = "wasm32"))]
            last_render_has_preview: false,
            global,
            wind,
            wind_time: 0.,
            prior_eye: Vec4::ZERO,
            samples,
            minerals,
            gas,
            river_light,
            seep_sites,
            sun,
            fixed_sun,
            sky,
            program,
            bake: Some(bake),
            meter,
            wash,
            focus,
            opacity,
            stream,
            plunge,
            rings,
            strikes,
            aeration,
            jumps,
            order,
            bubble_light,
            frames,
            ground,
            leaves,
            moss,
            water,
            curtain,
            jets,
            port: Default::default(),
            drops: vec![],
            film,
            litter,
            time: 0.,
            pending_dt: 0.,
            frame: 0,
            prev: Mat4::IDENTITY,
            last_dome: None,
            reflection: None,
        })
    }
    pub fn resize(&mut self, w: u32, h: u32, scale: f32) {
        let w = w.max(8);
        let h = h.max(8);
        let rw = ((w as f32 * scale).round() as u32).max(8);
        let rh = ((h as f32 * scale).round() as u32).max(8);
        if w != self.config.width || h != self.config.height {
            self.config.width = w;
            self.config.height = h;
            #[cfg(target_arch = "wasm32")]
            self.surface.configure(&self.d, &self.config);
            #[cfg(not(target_arch = "wasm32"))]
            {
                self.output_ring = (0..OUTPUT_RING_SIZE)
                    .map(|_| OutputSlot::new(&self.d, w, h))
                    .collect();
                self.ring_index = 0;
                self.preview_tex = self.d.create_texture(&TextureDescriptor {
                    label: Some("Ravine Preview RGBA8"),
                    size: Extent3d {
                        width: w,
                        height: h,
                        depth_or_array_layers: 1,
                    },
                    mip_level_count: 1,
                    sample_count: 1,
                    dimension: TextureDimension::D2,
                    format: self.config.format,
                    usage: TextureUsages::RENDER_ATTACHMENT | TextureUsages::COPY_SRC,
                    view_formats: &[],
                    texture_binding_view_dimension: None,
                });
                self.preview_view = self.preview_tex.create_view(&Default::default());
                self.last_render_has_preview = false;
            }
        } else if self.frames.size == [rw, rh] {
            return;
        }
        self.frames = Frames::new(
            &self.d,
            rw,
            rh,
            self.config.width,
            self.config.height,
            &self.program.screen,
            &self.meter,
            &self.wash,
        );
        self.frame = 0;
        self.last_dome = None;
        self.reflection = None;
    }
    fn cast(&self, pass: &mut RenderPass, vp: Mat4, view: View, i: usize) {
        pass.set_bind_group(0, &self.global[i].1, &[]);
        pass.set_pipeline(&self.program.shadow);
        for layer in &self.ground {
            layer.draw(pass, vp, view);
        }
        pass.set_pipeline(&self.program.shadow_leaves);
        for layer in &self.leaves {
            layer.draw(pass, vp, view);
        }
    }
    pub fn latency_ms(&self) -> f32 {
        self.latency.load(Ordering::Relaxed) as f32 * 0.001
    }
    pub fn frame_pending(&self) -> bool {
        self.pending.load(Ordering::Relaxed) > 0
    }
    #[cfg(feature = "probes")]
    pub fn cut(&mut self, time: f32) {
        self.q.write_buffer(&self.meter.value, 0, &[0; 16]);
        self.time = time;
        self.wind_time = time;
        self.pending_dt = 0.;
        self.frame = 0;
        self.last_dome = None;
        self.reflection = None;
        self.port = Default::default();
        self.wash.active = false;
    }
    /// Number of queued render frames, or zero when submission was skipped.
    #[cfg(target_arch = "wasm32")]
    pub fn draw(
        &mut self,
        c: &Camera,
        dt: f32,
        drift: &mut crate::drift::Drift,
        stone: &crate::geology::Stone,
    ) -> u32 {
        self.draw_inner(c, None, std::f32::consts::FRAC_PI_3, dt, drift, stone, true, 1.0, false, true)
    }

    #[cfg(not(target_arch = "wasm32"))]
    #[allow(clippy::too_many_arguments)]
    pub fn draw_external(
        &mut self,
        c: &Camera,
        up: V,
        fov_y: f32,
        dt: f32,
        drift: &mut crate::drift::Drift,
        stone: &crate::geology::Stone,
        include_sky: bool,
        exposure_scale: f32,
        upstream_filmic: bool,
        render_preview: bool,
    ) -> u32 {
        self.draw_inner(
            c,
            Some(up),
            fov_y,
            dt,
            drift,
            stone,
            include_sky,
            exposure_scale,
            upstream_filmic,
            render_preview,
        )
    }

    #[allow(clippy::too_many_arguments)]
    fn draw_inner(
        &mut self,
        c: &Camera,
        override_up: Option<V>,
        fov_y: f32,
        dt: f32,
        drift: &mut crate::drift::Drift,
        stone: &crate::geology::Stone,
        include_sky: bool,
        exposure_scale: f32,
        upstream_filmic: bool,
        render_preview: bool,
    ) -> u32 {
        // Keep the feeder, free fall and impact clocks together when
        // render submissions have to be skipped on a busy GPU.
        let elapsed = (self.pending_dt + dt).clamp(0., 0.061);
        self.time += elapsed - self.pending_dt;
        self.pending_dt = elapsed;
        // The analytic wind field is stable at longer intervals than
        // the water solver. Keep a breeze visible during slow frames,
        // bounding the movement across a pause in the browser.
        self.wind_time += dt.clamp(0., 0.1);
        if self.frame > 0 {
            self.wind_time = self.wind_time.min(self.prior_eye.w + 0.132);
        }
        let aspect = self.config.width as f32 / self.config.height as f32;
        self.port.update(c, aspect, dt, &mut self.drops);
        let leaves = drift.update(stone, c, self.time, dt.clamp(0., 0.1));
        #[cfg(target_arch = "wasm32")]
        // Keep simulating input while the GPU is busy. Rendering stale poses
        // into a long queue adds several frames of avoidable mouse latency.
        if self.pending.load(Ordering::Relaxed) >= 2 {
            return 0;
        }
        #[cfg(target_arch = "wasm32")]
        let output = match self.surface.get_current_texture() {
            CurrentSurfaceTexture::Success(t) | CurrentSurfaceTexture::Suboptimal(t) => t,
            _ => {
                self.surface.configure(&self.d, &self.config);
                return 0;
            }
        };
        #[cfg(not(target_arch = "wasm32"))]
        let _ = (include_sky, exposure_scale, upstream_filmic, render_preview);
        let dt = std::mem::take(&mut self.pending_dt);
        let mut enc = self.d.create_command_encoder(&Default::default());
        let wind_changed = self.wind.update(&mut enc, self.wind_time);
        self.wash
            .advance(&self.q, &mut enc, &self.port, aspect, dt, self.time);
        self.q.write_buffer(
            &self.litter,
            0,
            bytemuck::cast_slice(&crate::drift::contact_sheet(leaves)),
        );
        #[cfg(target_arch = "wasm32")]
        let view = output.texture.create_view(&Default::default());
        #[cfg(not(target_arch = "wasm32"))]
        let view = self.preview_view.clone();
        #[cfg(not(target_arch = "wasm32"))]
        let out_slot = {
            self.ring_index = (self.ring_index + 1) % self.output_ring.len();
            self.ring_index
        };
        #[cfg(not(target_arch = "wasm32"))]
        self.q.write_buffer(
            &self.lucia_params_buf,
            0,
            bytemuck::cast_slice(&[
                exposure_scale,
                if include_sky { 1.0f32 } else { 0.0f32 },
                0.0f32,
                0.0f32,
            ]),
        );
        let f = &self.frames;
        let programs = &self.program;
        let [w, h] = f.size.map(|x| x as f32);
        let light = v(-0.234, 1., -0.384).normalize();
        let center = v(0., 2., -4.);
        let shadow = |dir: V| {
            glam::camera::rh::proj::directx::orthographic(-16., 16., -28., 28., 1., 64.)
                * glam::camera::rh::view::look_at_mat4(center + dir * 32., center, -V::Z)
        };
        let sun = shadow(light);
        let sky = shadow(V::Y);
        // Centroids of the illuminated mist under gaps in the canopy.
        // The last two emitters represent diffuse return from the two
        // strips of sunlit sand along the east bank.
        let sources = [
            v(-1.918, 6.781, -17.11).extend(5.41),
            v(-0.231, 4.312, 15.646).extend(5.41),
            v(0.578, 4.54, -3.218).extend(0.166),
            v(-0.99, 5.39, -6.27).extend(1.37),
            v(2.614, 0.499, 4.721).extend(0.418),
            v(1.812, 0.37, -8.696).extend(0.327),
        ];
        let destinations = [
            v(1.414, 1.64, -10.95),
            v(0.86, 2.03, 10.01),
            v(-1.06, 1.12, -1.782),
            v(3.724, 0.254, -6.431),
            v(-2.451, 1.082, 2.752),
            v(-2.043, 2.28, -4.447),
        ];
        let windows = std::array::from_fn(|id| {
            let origin = sources[id];
            let aim = destinations[id];
            glam::camera::rh::proj::directx::perspective(1.901, 1., 0.21, 21.)
                * glam::camera::rh::view::look_at_mat4(origin.truncate(), aim, V::Y)
        });
        let mut proj = glam::camera::rh::proj::directx::perspective(fov_y.clamp(0.1, 2.5), w / h, 0.038, 105.);
        let camera = glam::camera::rh::view::look_to_mat4(c.eye, c.front(), override_up.unwrap_or(V::Y));
        let stable = proj * camera;
        let jitter = [
            (0., -0.1667),
            (-0.25, 0.1667),
            (0.25, -0.3889),
            (-0.375, -0.0556),
            (0.125, 0.2778),
            (-0.125, -0.2778),
            (0.375, 0.0556),
            (-0.4375, 0.3889),
        ][self.frame % 8];
        proj.z_axis.x += 2. * jitter.0 / w;
        proj.z_axis.y += 2. * jitter.1 / h;
        let main = proj * camera;
        // Keep transferring momentum to the pool even outside the
        // camera frustum. Nearby bubbles and the underside of the foam
        // still need the jet's light field after the camera submerges.
        let [clip_x, clip_y, clip_z, clip_w] =
            main.transpose().to_cols_array_2d().map(Vec4::from_array);
        let fall = v(-1.64, 2.46, -23.64);
        let plume = v(2.56, 2.85, 2.76);
        let visible = c.eye.z < -9.0
            || [
                clip_w + clip_x,
                clip_w - clip_x,
                clip_w + clip_y,
                clip_w - clip_y,
                clip_z,
            ]
            .iter()
            .all(|p| p.dot(fall.extend(1.)) + p.truncate().abs().dot(plume) >= 0.);
        self.stream.advance(&mut enc, dt);
        self.plunge.advance(&mut enc, dt, &self.opacity, visible);
        self.strikes.advance(&mut enc);
        self.rings
            .disturb(&mut enc, &self.plunge.atlas, self.seep_sites);
        self.aeration.advance(&mut enc, dt);
        self.jumps.advance(&mut enc);
        let show_bubbles = c.eye.y < 0.19 && (c.eye.z + 23.5).abs() < 14.8;
        if show_bubbles {
            self.order.sort(&mut enc);
        }
        if visible {
            self.bubble_light.scatter(&mut enc);
        }
        self.focus.trace(&mut enc);
        let plane = Mat4::from_scale(v(0.82, 0.82, 1.)) * stable;
        let mirror = plane * Mat4::from_scale(v(1., -1., 1.));
        // The circular view uses nonlinear projection in the vertex shader.
        // Its linear bounding box is only used for broad-phase culling.
        let dome = glam::camera::rh::proj::directx::orthographic(-17., 17., -17., 17., 0.01, 28.)
            * glam::camera::rh::view::look_to_mat4(c.eye - V::Y, V::Y, V::Z);
        let mut dome_shift = V::ZERO;
        let capture_channel = self.bake.is_some();
        for (i, vp) in [
            (2, sun),
            (3, sky),
            (5, windows[0]),
            (6, windows[1]),
            (7, windows[2]),
            (8, windows[3]),
            (9, windows[4]),
            (10, windows[5]),
            (4, dome),
            (1, mirror),
            (0, main),
        ] {
            let lighting = matches!(i, 2 | 3 | 5..=10);
            // The broad sky and bounced light integrate over a large
            // solid angle. Only the narrow sun needs live silhouettes.
            let sunlight = i == 2 && (wind_changed || c.eye != self.prior_eye.truncate());
            if lighting && self.bake.is_none() && !sunlight {
                continue;
            }
            if i == 4
                && let Some(bake) = self.bake.take()
            {
                bake.bake(&mut enc);
            }
            // The critical cone starts 41.4 degrees above the horizontal,
            // beyond a level 60-degree view on the quiet reach. Retain
            // a margin for ripple slope and the spray zone at the jet.
            if i == 4
                && (c.eye.y > 0.21
                    || c.pitch < -0.63
                    || (c.pitch < 0.025 && (-17.9..3.7).contains(&c.eye.z)))
            {
                continue;
            }
            if i == 1
                && ((c.eye.y > 0.33 && c.pitch > 0.86) || (c.eye.y < -0.31 && c.pitch < -0.58))
            {
                continue;
            }
            // The refracted hemisphere covers all directions. A head
            // turn doesn't change it. Short movements displace the exit
            // point of a ray. Reproject those from its stored range.
            if i == 4 {
                if let Some((frame, eye)) = self.last_dome
                    && self.frame > frame
                    && self.frame - frame < if c.eye.z < -17.9 { 2 } else { 3 }
                    && c.eye.distance_squared(eye) < 0.051 * 0.051
                {
                    dome_shift = c.eye - eye;
                    continue;
                }
                self.last_dome = Some((self.frame, c.eye));
            }
            if i == 1 {
                // Stagger the reflection with the upward view when both
                // were required on entering the water.
                if let Some(old) = &self.reflection
                    && old.covers(c, self.frame, self.time)
                    && !self
                        .last_dome
                        .is_some_and(|(frame, _)| frame == old.frame && self.frame == frame + 1)
                {
                    continue;
                }
                self.reflection = Some(Reflection {
                    projection: plane,
                    eye: c.eye,
                    yaw: c.yaw,
                    pitch: c.pitch,
                    frame: self.frame,
                    time: self.time,
                });
            }
            let eye = if i == 1 {
                c.eye * v(1., -1., 1.)
            } else {
                c.eye
            };
            let globals = Globals {
                vp: vp.to_cols_array(),
                inv: vp.inverse().to_cols_array(),
                sun: sun.to_cols_array(),
                sky: sky.to_cols_array(),
                history: self.prev.to_cols_array(),
                windows: windows.map(|m| m.to_cols_array()),
                sources: sources.map(|v| v.to_array()),
                mirror: self
                    .reflection
                    .as_ref()
                    .map_or(plane, |r| r.projection)
                    .to_cols_array(),
                dome_shift: dome_shift.extend(dome_shift.length_squared()).to_array(),
                rock_pools: radiance::REACH.map(|p| p.extend(0.).to_array()),
                cascade: {
                    use crate::hydraulics::{BRINK, IMPACT};
                    [BRINK.x, BRINK.z, IMPACT.x, IMPACT.z]
                },
                lip: {
                    use crate::hydraulics::{AXIAL_SPEED, BRINK, FLIGHT_TIME, WIDTH_AT_LIP};
                    [WIDTH_AT_LIP, BRINK.y, AXIAL_SPEED, FLIGHT_TIME]
                },
                eye: eye.extend(self.time).to_array(),
                prior_eye: self.prior_eye.to_array(),
                breeze: [
                    self.wind_time,
                    crate::shelter::DRIFT.x,
                    crate::shelter::DRIFT.z,
                    2.36,
                ],
                sky_mode: [if include_sky { 1.0 } else { 0.0 }, 0.0, 0.0, 0.0],
                wind_origin: crate::shelter::ORIGIN
                    .extend(crate::shelter::STEP)
                    .to_array(),
                light: light.extend(i as f32).to_array(),
                res: [
                    w,
                    h,
                    (self.frame % 1024) as f32,
                    // Negative intervals invalidate the temporal history.
                    if self.frame == 0 { -1. } else { dt },
                ],
                motion: c.velocity.extend(c.splash).to_array(),
                wake: c
                    .wake
                    .extend(
                        (u8::from(!self.drops.is_empty()) + 2 * u8::from(self.wash.active)) as f32,
                    )
                    .to_array(),
                sample: [
                    -jitter.0 / w,
                    jitter.1 / h,
                    1. / self.config.width as f32,
                    1. / self.config.height as f32,
                ],
            };
            if i == 0 && capture_channel {
                self.capture_channel(&mut enc, globals);
            }
            self.q
                .write_buffer(&self.global[i].0, 0, bytemuck::bytes_of(&globals));
            if i == 2 {
                if self.bake.is_some() {
                    let mut pass = begin(&mut enc, None, Some(&self.fixed_sun));
                    self.cast(&mut pass, vp, View::Fixed, i);
                }
                let base = self.fixed_sun.texture();
                enc.copy_texture_to_texture(
                    base.as_image_copy(),
                    self.sun.texture().as_image_copy(),
                    base.size(),
                );
                let mut pass = enc.begin_render_pass(&RenderPassDescriptor {
                    depth_stencil_attachment: Some(RenderPassDepthStencilAttachment {
                        view: &self.sun,
                        depth_ops: Some(Operations {
                            load: LoadOp::Load,
                            store: StoreOp::Store,
                        }),
                        stencil_ops: None,
                    }),
                    ..Default::default()
                });
                self.cast(&mut pass, vp, View::Mobile, i);
                continue;
            }
            let (color, depth) = match i {
                0 => (Some(&f.composed), &f.depth),
                1 => (Some(&f.reflection), &f.reflect_depth),
                4 => (Some(&f.canopy), &f.canopy_depth),
                3 => (None, &self.sky[0]),
                _ => (None, &self.sky[i - 4]),
            };
            let mut pass = begin_layers(
                &mut enc,
                [
                    color,
                    (i == 0).then_some(&f.jets),
                    (i == 0).then_some(&f.displacement),
                    (i == 0).then_some(&f.behind),
                ],
                Some(depth),
            );
            if lighting {
                self.cast(&mut pass, vp, View::Solid, i);
            } else {
                pass.set_bind_group(0, &self.global[i].1, &[]);
                pass.set_bind_group(1, &self.minerals, &[]);
                pass.set_pipeline(if i != 0 {
                    &programs.mirror_ground
                } else {
                    &programs.ground
                });
                let view = if i == 4 {
                    View::Dome
                } else if i == 1 {
                    View::Mirror(c.eye.y)
                } else {
                    View::Camera(c.eye)
                };
                for layer in &self.ground {
                    layer.draw(&mut pass, vp, view);
                }
                pass.set_bind_group(1, &self.samples, &[]);
                pass.set_pipeline(if i != 0 {
                    &programs.mirror_leaves
                } else {
                    &programs.leaves
                });
                for layer in &self.leaves {
                    layer.draw(&mut pass, vp, view);
                }
                if i == 0 {
                    pass.set_pipeline(&programs.whorls);
                    self.moss.draw(&mut pass, vp, c.eye);
                    pass.set_pipeline(&programs.drift);
                    pass.set_vertex_buffer(0, self.litter.slice(..));
                    // 40 rows of ten quads and a six-sided petiole.
                    pass.draw(0..6 * (40 * 10 + 6 * 6), 0..leaves.len() as u32);
                }
                let reflect_water = i == 4 || (i == 1 && c.eye.y >= -0.087);
                if reflect_water {
                    pass.set_pipeline(&programs.mirror_fall);
                    pass.set_bind_group(1, &self.gas, &[]);
                    // Only the elevated riffles can appear in the air
                    // beyond the first crossing of the pool surface.
                    self.water.draw(&mut pass, vp, View::Mirror(1.));
                    self.curtain.draw(&mut pass, vp, view);
                    pass.set_bind_group(1, &self.samples, &[]);
                }
                pass.set_pipeline(if i == 0 {
                    &programs.opening
                } else {
                    &programs.sky
                });
                pass.draw(0..3, 0..1);
                // Blend the torn-away filaments only after their entire
                // background is present, leaving the range channel intact.
                if reflect_water {
                    pass.set_pipeline(&programs.mirror_spray);
                    pass.set_bind_group(1, &self.gas, &[]);
                    self.jets.draw(&mut pass, vp, view);
                }
            }
        }
        {
            let mut pass = begin(&mut enc, Some(&f.scene), None);
            pass.set_pipeline(&programs.geology);
            pass.set_bind_group(0, &self.global[0].1, &[]);
            pass.set_bind_group(1, &self.minerals, &[]);
            pass.set_bind_group(2, &f.visible, &[]);
            pass.draw(0..3, 0..1);
        }
        // Preserve the pool underneath the curtain. A partially torn jet
        // reveals foam and the river's reflection even at grazing angles.
        for (mesh, program, layers) in [
            (&self.water, &programs.water, [Some(&f.layers[0]), None]),
            (
                &self.curtain,
                &programs.curtain,
                [Some(&f.layers[1]), Some(&f.layers[4])],
            ),
        ] {
            let mut pass = begin_layers(&mut enc, layers, Some(&f.water_depth));
            pass.set_bind_group(0, &self.global[0].1, &[]);
            pass.set_bind_group(1, &self.samples, &[]);
            pass.set_bind_group(2, &f.opaque, &[]);
            pass.set_pipeline(program);
            mesh.draw(&mut pass, main, View::Solid);
        }
        // Optical depths of the broken streams add, independently of
        // draw order. Only the intact sheet needs a nearest interface.
        {
            let mut pass = begin_layers(
                &mut enc,
                [
                    Some(&f.jets),
                    Some(&f.transport),
                    Some(&f.layers[2]),
                    Some(&f.layers[3]),
                ],
                None,
            );
            if c.eye.y > -0.22 {
                pass.set_pipeline(&programs.aeration);
                pass.set_bind_group(0, &self.global[0].1, &[]);
                pass.set_bind_group(1, &self.gas, &[]);
                pass.set_bind_group(2, &f.volume, &[]);
                self.jets.draw(&mut pass, main, View::Solid);
            }
        }
        let k = self.frame % 2;
        for (pipe, binding, target) in [
            (&programs.rays, &f.volume, &f.rays),
            (&programs.mist, &f.scattering, &f.mist),
            (&programs.continuous, &f.background, &f.behind),
            (&programs.dispersed, &f.refraction, &f.layers[5]),
            (&programs.compose, &f.mix, &f.composed),
            (&programs.resolve, &f.taa[k], &f.history[k]),
            (&programs.finish, &f.lens[k], &view),
        ] {
            if pipe == &programs.resolve {
                self.meter.measure(&self.q, &mut enc, &f.metering, dt);
            }
            // Jet moments are dead after temporal resolution. The port
            // reuses the same texture to accumulate the lens film.
            if pipe == &programs.finish && !self.drops.is_empty() {
                self.q
                    .write_buffer(&self.film, 0, bytemuck::cast_slice(&self.drops));
                let mut pass = begin(&mut enc, Some(&f.jets), None);
                pass.set_pipeline(&programs.drops);
                pass.set_bind_group(0, &self.global[0].1, &[]);
                pass.set_bind_group(1, &self.samples, &[]);
                pass.set_vertex_buffer(0, self.film.slice(..));
                pass.draw(0..self.drops.len() as u32, 0..1);
            }
            let mut pass = if pipe == &programs.compose {
                begin_layers(&mut enc, [Some(target), Some(&f.particles)], None)
            } else if pipe == &programs.continuous {
                begin_layers(&mut enc, [Some(target), Some(&f.layers[6])], None)
            } else if pipe == &programs.rays {
                begin_layers(&mut enc, [Some(target), Some(&f.extinction)], None)
            } else if pipe == &programs.resolve {
                begin_layers(&mut enc, [Some(target), Some(&f.coverage[k])], None)
            } else {
                #[cfg(not(target_arch = "wasm32"))]
                if pipe == &programs.finish && !render_preview {
                    // Skip RGBA8 preview render pass when only HDR + depth are needed.
                    continue;
                }
                begin(&mut enc, Some(target), None)
            };
            pass.set_pipeline(pipe);
            pass.set_bind_group(0, &self.global[0].1, &[]);
            let material = if pipe == &programs.continuous {
                &self.river_light
            } else if pipe == &programs.mist
                || pipe == &programs.compose
                || pipe == &programs.dispersed
            {
                &self.gas
            } else {
                &self.samples
            };
            pass.set_bind_group(1, material, &[]);
            pass.set_bind_group(2, binding, &[]);
            pass.draw(0..3, 0..1);
            if pipe == &programs.compose {
                // Drops are depth tested against both the dry world and the
                // nearest water surface by the particle shader.
                let distance = -23.5 - c.eye.z;
                let visible = distance.abs() < 5.3 || c.front().z < 0.32;
                pass.set_pipeline(&programs.spray);
                pass.set_bind_group(2, &f.droplets, &[]);
                // A surface bubble presents a thin dome to air and
                // a submerged bowl to the returning underwater ray.
                if visible && distance.abs() < 7.7 {
                    pass.draw(0..6, 35800..35800 + aeration::CAPS);
                }
                if visible && c.eye.y > -0.19 {
                    if distance.abs() < 7.7 {
                        pass.draw(0..6, 99440..aeration::DROPS);
                    }
                    let count = if distance.abs() > 10. { 8700 } else { 26000 };
                    pass.draw(0..6, 0..count);
                    if distance.abs() < 9.7 {
                        pass.draw(0..6, 84200..99440);
                    }
                }
                // One descending drop and up to four satellites
                // from the collar and central rebound at landing.
                let seeps = aeration::DROPS + aeration::BUBBLES;
                let rebounds = seeps + 5 * self.seep_sites;
                let rising = rebounds + crate::contacts::COUNT;
                if c.eye.y > -0.19 {
                    pass.draw(0..6, seeps..rebounds);
                    if distance.abs() < 8.6 {
                        pass.draw(0..6, rebounds..rising);
                    }
                }
                // A vertical ascent or a wide lens can see over either lip.
                // Keep spray in the frustum through turns and dives.
                pass.draw(0..6, jumps::RAPIDS.start..jumps::FEEDER.end);
                if c.eye.y < 0.19 {
                    pass.draw(0..6, 26000..35800);
                    // Small releases of air along the submerged channel.
                    pass.draw(0..6, rising..rising + 640 * 5);
                    if show_bubbles {
                        pass.set_pipeline(&programs.bubbles);
                        self.order.draw(&mut pass);
                    }
                }
            }
        }
        #[cfg(not(target_arch = "wasm32"))]
        {
            let slot = &self.output_ring[out_slot];
            let mut pass = begin_layers(
                &mut enc,
                [Some(&slot.hdr_view), Some(&slot.depth_view)],
                None,
            );
            pass.set_pipeline(if upstream_filmic {
                &programs.finish_filmic
            } else {
                &programs.finish_hdr
            });
            pass.set_bind_group(0, &self.global[0].1, &[]);
            pass.set_bind_group(1, &self.samples, &[]);
            pass.set_bind_group(2, &f.lens[k], &[]);
            pass.set_bind_group(3, &self.lucia_params_bg, &[]);
            pass.draw(0..3, 0..1);
            self.last_render_has_preview = render_preview;
        }
        self.prev = stable;
        self.prior_eye = c.eye.extend(self.wind_time);
        self.frame += 1;
        let start = now_ms();
        self.q.submit([enc.finish()]);
        #[cfg(not(target_arch = "wasm32"))]
        let _ = self.d.poll(PollType::Poll);
        #[cfg(target_arch = "wasm32")]
        self.q.present(output);
        let pending = self.pending.clone();
        let queued = 1 + pending.fetch_add(1, Ordering::Relaxed);
        let latency = self.latency.clone();
        self.q.on_submitted_work_done(move || {
            // Completion includes the queue, device work and browser scheduling.
            latency.store(((now_ms() - start) * 1000.) as u32, Ordering::Relaxed);
            pending.fetch_sub(1, Ordering::Relaxed);
        });
        queued
    }

    #[cfg(not(target_arch = "wasm32"))]
    pub fn wait_idle(&self) {
        let _ = self.d.poll(PollType::Wait {
            submission_index: None,
            timeout: None,
        });
    }

    #[cfg(not(target_arch = "wasm32"))]
    pub fn size(&self) -> (u32, u32) {
        (self.config.width, self.config.height)
    }

    #[cfg(not(target_arch = "wasm32"))]
    pub fn reset_temporal(&mut self, time: f32) {
        self.q.write_buffer(&self.meter.value, 0, &[0; 16]);
        self.time = time;
        self.wind_time = time;
        self.pending_dt = 0.;
        self.frame = 0;
        self.last_dome = None;
        self.reflection = None;
        self.port = Default::default();
        self.wash.active = false;
    }

    #[cfg(not(target_arch = "wasm32"))]
    fn readback_texture(&self, tex: &Texture, bpp: u32) -> Result<Vec<u8>, String> {
        let w = self.config.width;
        let h = self.config.height;
        let row_bytes = w * bpp;
        let align = COPY_BYTES_PER_ROW_ALIGNMENT;
        let padded_row = (row_bytes + align - 1) & !(align - 1);
        let total = padded_row as u64 * h as u64;
        let staging = self.d.create_buffer(&BufferDescriptor {
            label: Some("Ravine Readback"),
            size: total,
            usage: BufferUsages::MAP_READ | BufferUsages::COPY_DST,
            mapped_at_creation: false,
        });
        let mut enc = self.d.create_command_encoder(&Default::default());
        enc.copy_texture_to_buffer(
            TexelCopyTextureInfo {
                texture: tex,
                mip_level: 0,
                origin: Origin3d::ZERO,
                aspect: TextureAspect::All,
            },
            TexelCopyBufferInfo {
                buffer: &staging,
                layout: TexelCopyBufferLayout {
                    offset: 0,
                    bytes_per_row: Some(padded_row),
                    rows_per_image: Some(h),
                },
            },
            Extent3d {
                width: w,
                height: h,
                depth_or_array_layers: 1,
            },
        );
        self.q.submit([enc.finish()]);
        let slice = staging.slice(..);
        let (tx, rx) = std::sync::mpsc::channel();
        slice.map_async(MapMode::Read, move |res| {
            let _ = tx.send(res);
        });
        let _ = self.d.poll(PollType::Wait {
            submission_index: None,
            timeout: None,
        });
        rx.recv()
            .map_err(|_| "Readback channel closed".to_string())?
            .map_err(|e| format!("Buffer map failed: {e}"))?;
        let data = slice
            .get_mapped_range()
            .map_err(|e| format!("Buffer map range failed: {e}"))?;
        let mut out = vec![0u8; (row_bytes as usize) * (h as usize)];
        for y in 0..(h as usize) {
            let src_start = y * (padded_row as usize);
            let dst_start = y * (row_bytes as usize);
            out[dst_start..dst_start + (row_bytes as usize)]
                .copy_from_slice(&data[src_start..src_start + (row_bytes as usize)]);
        }
        drop(data);
        staging.unmap();
        Ok(out)
    }

    #[cfg(not(target_arch = "wasm32"))]
    pub fn readback_hdr_and_depth(&self) -> Result<(Vec<u8>, Vec<u8>), String> {
        let slot = &self.output_ring[self.ring_index];
        let hdr = self.readback_texture(&slot.hdr_tex, 8)?;
        let depth = self.readback_texture(&slot.depth_tex, 4)?;
        Ok((hdr, depth))
    }

    #[cfg(not(target_arch = "wasm32"))]
    pub fn readback_rgba8(&self) -> Result<Vec<u8>, String> {
        if !self.last_render_has_preview {
            return Err("Last render did not write preview RGBA8 target".to_string());
        }
        self.readback_texture(&self.preview_tex, 4)
    }

    #[cfg(not(target_arch = "wasm32"))]
    pub fn native_metal_output(&self) -> NativeMetalOutput {
        #[cfg(target_os = "macos")]
        {
            let slot = &self.output_ring[self.ring_index];
            let device = unsafe {
                self.d
                    .as_hal::<wgpu::hal::api::Metal>()
                    .map(|dev| (&**dev.raw_device() as *const _) as *mut std::ffi::c_void)
            }
            .unwrap_or(std::ptr::null_mut());
            let queue = unsafe {
                self.q
                    .as_hal::<wgpu::hal::api::Metal>()
                    .map(|q| (q.as_raw() as *const _) as *mut std::ffi::c_void)
            }
            .unwrap_or(std::ptr::null_mut());
            let hdr_texture = unsafe {
                slot.hdr_tex
                    .as_hal::<wgpu::hal::api::Metal>()
                    .map(|t| (t.raw_handle() as *const _) as *mut std::ffi::c_void)
            }
            .unwrap_or(std::ptr::null_mut());
            let depth_texture = unsafe {
                slot.depth_tex
                    .as_hal::<wgpu::hal::api::Metal>()
                    .map(|t| (t.raw_handle() as *const _) as *mut std::ffi::c_void)
            }
            .unwrap_or(std::ptr::null_mut());
            return NativeMetalOutput {
                device,
                queue,
                hdr_texture,
                depth_texture,
                width: self.config.width,
                height: self.config.height,
            };
        }
        #[cfg(not(target_os = "macos"))]
        {
            NativeMetalOutput {
                width: self.config.width,
                height: self.config.height,
                ..Default::default()
            }
        }
    }
}

fn begin<'a>(
    enc: &'a mut CommandEncoder,
    color: Option<&TextureView>,
    depth: Option<&TextureView>,
) -> RenderPass<'a> {
    begin_layers(enc, [color], depth)
}
fn begin_layers<'a, const N: usize>(
    enc: &'a mut CommandEncoder,
    layers: [Option<&TextureView>; N],
    depth: Option<&TextureView>,
) -> RenderPass<'a> {
    let colors = layers.map(|opt| {
        opt.map(|view| RenderPassColorAttachment {
            view,
            depth_slice: None,
            resolve_target: None,
            ops: Operations {
                load: LoadOp::Clear(Color::TRANSPARENT),
                store: StoreOp::Store,
            },
        })
    });
    enc.begin_render_pass(&RenderPassDescriptor {
        color_attachments: &colors[..layers.iter().flatten().count()],
        depth_stencil_attachment: depth.map(|view| RenderPassDepthStencilAttachment {
            view,
            depth_ops: Some(Operations {
                load: LoadOp::Clear(1.),
                store: StoreOp::Store,
            }),
            stencil_ops: None,
        }),
        ..Default::default()
    })
}
