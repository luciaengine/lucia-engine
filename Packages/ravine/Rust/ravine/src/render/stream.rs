use super::*;
use crate::hydraulics::{LENGTH, POOL, WIDTH};
const _: () = assert!(crate::hydraulics::FROTH[0] <= radiance::OFFSET);

// The two storage textures alternate at a fixed 240 Hz hydrodynamic
// timestep. Keep full precision in the solver. Rounding the elevation to
// half precision every step loses appreciable flow over a long cascade.
pub(super) struct Stream {
    initial: Option<ComputePipeline>,
    solver: ComputePipeline,
    pack: ComputePipeline,
    bindings: [BindGroup; 2],
    elapsed: f32,
}
impl Stream {
    pub fn new(device: &Device, q: &Queue, field: &[u8]) -> (Self, TextureView) {
        let size = Extent3d {
            width: WIDTH,
            height: LENGTH,
            depth_or_array_layers: 1,
        };
        let desc = TextureDescriptor {
            label: Some("Bathymetry"),
            size,
            mip_level_count: 1,
            sample_count: 1,
            dimension: TextureDimension::D2,
            format: TextureFormat::Rg32Float,
            usage: TextureUsages::TEXTURE_BINDING | TextureUsages::COPY_DST,
            view_formats: &[],
            texture_binding_view_dimension: None,
        };
        let terrain = device
            .create_texture_with_data(q, &desc, util::TextureDataOrder::LayerMajor, field)
            .create_view(&Default::default());
        let state = |format| {
            device
                .create_texture(&TextureDescriptor {
                    label: Some("Stream state"),
                    format,
                    usage: TextureUsages::STORAGE_BINDING | TextureUsages::TEXTURE_BINDING,
                    ..desc
                })
                .create_view(&Default::default())
        };
        let input = BindingType::Texture {
            sample_type: TextureSampleType::Float { filterable: false },
            view_dimension: TextureViewDimension::D2,
            multisampled: false,
        };
        let output = |format| BindingType::StorageTexture {
            access: StorageTextureAccess::WriteOnly,
            format,
            view_dimension: TextureViewDimension::D2,
        };
        let slot = |binding, ty| BindGroupLayoutEntry {
            binding,
            ty,
            visibility: ShaderStages::COMPUTE,
            count: None,
        };
        let layout = device.create_bind_group_layout(&BindGroupLayoutDescriptor {
            label: Some("Stream"),
            entries: &[
                slot(0, input),
                slot(1, input),
                slot(2, output(Format::Rgba32Float)),
                slot(3, output(HDR)),
                slot(
                    4,
                    BindingType::Buffer {
                        ty: BufferBindingType::Storage { read_only: false },
                        has_dynamic_offset: false,
                        min_binding_size: None,
                    },
                ),
            ],
        });
        let pl = device.create_pipeline_layout(&PipelineLayoutDescriptor {
            label: Some("Shallow water"),
            bind_group_layouts: &[Some(&layout)],
            immediate_size: 0,
        });
        let module = shader(device, &[include_str!("../../shaders/hydraulics.wgsl")]);
        let make = |name| {
            device.create_compute_pipeline(&ComputePipelineDescriptor {
                label: Some(name),
                layout: Some(&pl),
                module: &module,
                entry_point: Some(name),
                compilation_options: Default::default(),
                cache: None,
            })
        };
        let a = state(Format::Rgba32Float);
        let b = state(Format::Rgba32Float);
        // Two inlet clocks per column plus 32 columns of the feeder,
        // with a cursor and 256 vec4 samples
        // in each column. The ring holds just over a full second of flow.
        let discharge = device.create_buffer(&BufferDescriptor {
            label: Some("Spill history"),
            size: u64::from(WIDTH) * 2 * 4 + 32 * 257 * 16,
            usage: BufferUsages::STORAGE,
            mapped_at_creation: false,
        });
        // Pack the flow and the local wave simulation into one filtered
        // texture to fit within the WebGPU sampled texture limit.
        let view = device
            .create_texture(&TextureDescriptor {
                label: Some("Channels and plunge pool"),
                format: HDR,
                usage: TextureUsages::STORAGE_BINDING
                    | TextureUsages::TEXTURE_BINDING
                    | TextureUsages::COPY_DST,
                size: Extent3d {
                    width: radiance::OFFSET + radiance::WIDTH,
                    height: (LENGTH + POOL + crate::hydraulics::FROTH[1])
                        .max(shelf::OFFSET + shelf::HEIGHT),
                    ..size
                },
                ..desc
            })
            .create_view(&Default::default());
        let bind = |x, y| {
            group(
                device,
                &layout,
                &[
                    BindingResource::TextureView(&terrain),
                    BindingResource::TextureView(x),
                    BindingResource::TextureView(y),
                    BindingResource::TextureView(&view),
                    discharge.as_entire_binding(),
                ],
            )
        };
        let bindings = [bind(&a, &b), bind(&b, &a)];
        (
            Self {
                initial: Some(make("initial")),
                solver: make("advance"),
                pack: make("pack"),
                bindings,
                elapsed: 0.,
            },
            view,
        )
    }
    pub fn advance(&mut self, enc: &mut CommandEncoder, dt: f32) {
        self.elapsed += dt.clamp(0., 0.061);
        let mut pairs = (self.elapsed * 120.).floor() as usize;
        self.elapsed -= pairs as f32 / 120.;
        let mut pass = enc.begin_compute_pass(&Default::default());
        if let Some(init) = self.initial.take() {
            pass.set_pipeline(&init);
            pass.set_bind_group(0, &self.bindings[1], &[]);
            pass.dispatch_workgroups(WIDTH / 8, LENGTH / 8, 1);
            pairs += 36;
        }
        pass.set_pipeline(&self.solver);
        for _ in 0..pairs {
            for binding in &self.bindings {
                pass.set_bind_group(0, binding, &[]);
                pass.dispatch_workgroups(WIDTH / 8, LENGTH / 8, 1);
            }
        }
        if pairs > 0 {
            pass.set_pipeline(&self.pack);
            pass.set_bind_group(0, &self.bindings[0], &[]);
            pass.dispatch_workgroups(WIDTH / 8, LENGTH / 8, 1);
        }
    }
}
