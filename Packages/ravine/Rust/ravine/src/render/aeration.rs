use super::*;
use crate::hydraulics::{BASIN, BUBBLE_STRIDE};

pub(super) const CAPS: u32 = 36_000;
pub(super) const PRIMARY: u32 = 4 * CAPS;
pub(super) const BUBBLES: u32 = 3 * BASIN[0] * BASIN[1] * BASIN[2];
pub(super) const DROPS: u32 = 99_440 + 3072 * 8;

// Each transport thread owns three trajectories. Only the longest
// lived class can transfer into the surface cap population.
const _: () = assert!(PRIMARY < BASIN[0] * BASIN[1] * BASIN[2]);

/// Local 3D solve under the falls. The RGBA state stores face velocities
/// and the air fraction. Auxiliary volumes are reused at every substep.
pub(super) struct Aeration {
    transport: ComputePipeline,
    global: BindGroup,
    fluid: BindGroup,
    pub bubbles: Buffer,
    divergence: ComputePipeline,
    relax: ComputePipeline,
    project: ComputePipeline,
    gradient: [BindGroup; 3],
    elapsed: f32,
}

impl Aeration {
    pub fn new(
        d: &Device,
        q: &Queue,
        inputs: &WaterInputs,
        eddies: &TextureView,
        cavity: &[u8],
    ) -> (Self, TextureView) {
        let [width, height, depth_or_array_layers] = BASIN;
        let desc = TextureDescriptor {
            label: Some("Plunge cavity"),
            size: Extent3d {
                width,
                height,
                depth_or_array_layers,
            },
            dimension: TextureDimension::D3,
            mip_level_count: 1,
            sample_count: 1,
            format: Format::R8Unorm,
            usage: TextureUsages::TEXTURE_BINDING | TextureUsages::COPY_DST,
            view_formats: &[],
            texture_binding_view_dimension: None,
        };
        let mask = d
            .create_texture_with_data(q, &desc, util::TextureDataOrder::LayerMajor, cavity)
            .create_view(&Default::default());
        let volume = |label| {
            d.create_texture(&TextureDescriptor {
                label: Some(label),
                format: HDR,
                usage: TextureUsages::TEXTURE_BINDING
                    | TextureUsages::STORAGE_BINDING
                    | TextureUsages::COPY_SRC,
                ..desc
            })
            .create_view(&Default::default())
        };
        let state = volume("Water and air");
        let predicted = volume("Before projection");
        let p0 = volume("Pressure");
        let p1 = volume("Intermediate pressure");
        let bubbles = d.create_buffer(&BufferDescriptor {
            label: Some("Resolved bubbles"),
            // Only the largest class persists as visible surface caps.
            size: u64::from(BUBBLES + CAPS) * u64::from(BUBBLE_STRIDE),
            usage: BufferUsages::STORAGE,
            mapped_at_creation: false,
        });
        let transport = d.create_compute_pipeline(&ComputePipelineDescriptor {
            label: Some("Entrained air"),
            layout: None,
            module: &shader(
                d,
                &[
                    COMMON,
                    ENV,
                    WAVES,
                    GAS,
                    include_str!("../../shaders/entrain.wgsl"),
                ],
            ),
            entry_point: Some("entrain"),
            compilation_options: Default::default(),
            cache: None,
        });
        let global = group(
            d,
            &transport.get_bind_group_layout(0),
            &[inputs.uniform.as_entire_binding()],
        );
        let mut entries = inputs.entries().to_vec();
        for (binding, t) in [(6, &state), (7, eddies), (11, &mask), (12, &predicted)] {
            entries.push(BindGroupEntry {
                binding,
                resource: BindingResource::TextureView(t),
            });
        }
        entries.push(BindGroupEntry {
            binding: 13,
            resource: bubbles.as_entire_binding(),
        });
        let fluid = d.create_bind_group(&BindGroupDescriptor {
            label: Some("Injection and advection"),
            layout: &transport.get_bind_group_layout(1),
            entries: &entries,
        });
        let read = BindingType::Texture {
            sample_type: TextureSampleType::Float { filterable: true },
            view_dimension: TextureViewDimension::D3,
            multisampled: false,
        };
        let write = BindingType::StorageTexture {
            access: StorageTextureAccess::WriteOnly,
            format: HDR,
            view_dimension: TextureViewDimension::D3,
        };
        let layout = d.create_bind_group_layout(&BindGroupLayoutDescriptor {
            label: Some("Projection"),
            entries: &[0, 1, 2, 3].map(|binding| BindGroupLayoutEntry {
                binding,
                ty: if binding == 3 { write } else { read },
                visibility: ShaderStages::COMPUTE,
                count: None,
            }),
        });
        let program = d.create_pipeline_layout(&PipelineLayoutDescriptor {
            label: None,
            bind_group_layouts: &[Some(&layout)],
            immediate_size: 0,
        });
        let module = shader(d, &[include_str!("../../shaders/projection.wgsl")]);
        let compute = |entry| {
            d.create_compute_pipeline(&ComputePipelineDescriptor {
                label: Some(entry),
                layout: Some(&program),
                module: &module,
                entry_point: Some(entry),
                compilation_options: Default::default(),
                cache: None,
            })
        };
        let pair = |pressure, out| {
            group(
                d,
                &layout,
                &[&predicted, pressure, &mask, out].map(BindingResource::TextureView),
            )
        };
        let gradient = [pair(&p0, &p1), pair(&p1, &p0), pair(&p0, &state)];
        (
            Self {
                transport,
                global,
                fluid,
                bubbles,
                divergence: compute("divergence"),
                relax: compute("relax"),
                project: compute("project"),
                gradient,
                elapsed: 0.,
            },
            state,
        )
    }
    pub fn advance(&mut self, enc: &mut CommandEncoder, dt: f32) {
        self.elapsed += dt.clamp(0., 0.067);
        let steps = (self.elapsed * 60.).floor() as usize;
        if steps == 0 {
            return;
        }
        self.elapsed -= steps as f32 / 60.;
        let [x, y, z] = BASIN.map(|n| n / 4);
        let mut pass = enc.begin_compute_pass(&Default::default());
        for _ in 0..steps {
            pass.set_pipeline(&self.transport);
            pass.set_bind_group(0, &self.global, &[]);
            pass.set_bind_group(1, &self.fluid, &[]);
            pass.dispatch_workgroups(x, y, z);
            pass.set_pipeline(&self.divergence);
            pass.set_bind_group(0, &self.gradient[0], &[]);
            pass.dispatch_workgroups(x, y, z);
            pass.set_pipeline(&self.relax);
            for i in [1, 0, 1, 0, 1] {
                pass.set_bind_group(0, &self.gradient[i], &[]);
                pass.dispatch_workgroups(x, y, z);
            }
            pass.set_pipeline(&self.project);
            pass.set_bind_group(0, &self.gradient[2], &[]);
            pass.dispatch_workgroups(x, y, z);
        }
    }
}
