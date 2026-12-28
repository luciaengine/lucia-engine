//! Static diffuse transport. All stages run after the shadow maps are
//! recorded. Only the directional field survives the first frame.
use super::*;

const LEVELS: u32 = 4;
const FIELDS: u32 = 6;

struct Stage {
    pipeline: ComputePipeline,
    bindings: BindGroup,
    grid: [u32; 3],
}
pub(super) struct LightBake {
    stages: Vec<Stage>,
}

impl LightBake {
    pub fn new(
        d: &Device,
        q: &Queue,
        field: &[u8],
        sun: &TextureView,
        sky: &TextureView,
        uniform: &Buffer,
        clamp: &Sampler,
    ) -> (Self, TextureView) {
        let [width, height, depth_or_array_layers] = crate::lighting::SIZE;
        let desc = TextureDescriptor {
            label: Some("Canopy light transport"),
            size: Extent3d {
                width,
                height,
                depth_or_array_layers,
            },
            mip_level_count: 1,
            sample_count: 1,
            dimension: TextureDimension::D3,
            format: HDR,
            usage: TextureUsages::TEXTURE_BINDING | TextureUsages::STORAGE_BINDING,
            view_formats: &[],
            texture_binding_view_dimension: None,
        };
        let raw = d
            .create_texture_with_data(
                q,
                &TextureDescriptor {
                    format: Format::Rgba8Unorm,
                    ..desc
                },
                util::TextureDataOrder::LayerMajor,
                field,
            )
            .create_view(&Default::default());
        let pyramid = |label| {
            d.create_texture(&TextureDescriptor {
                label: Some(label),
                mip_level_count: LEVELS,
                ..desc
            })
        };
        let direct = pyramid("Incident sunlight and sky");
        let bounced = pyramid("Reflected diffuse light");
        let probes = d
            .create_texture(&TextureDescriptor {
                label: Some("Directional irradiance field"),
                size: Extent3d {
                    width: width * FIELDS,
                    ..desc.size
                },
                ..desc
            })
            .create_view(&Default::default());
        let module = shader(
            d,
            &[
                include_str!("../../shaders/globals.wgsl"),
                include_str!("../../shaders/irradiance.wgsl"),
            ],
        );
        let make = |name| {
            d.create_compute_pipeline(&ComputePipelineDescriptor {
                label: Some(name),
                layout: None,
                entry_point: Some(name),
                module: &module,
                compilation_options: Default::default(),
                cache: None,
            })
        };
        let inject = make("inject");
        let merge = make("mergeCells");
        let bounce = make("returnLight");
        let gather = make("gather");
        let mut stages = Vec::new();
        let slice = |texture: &Texture, level| {
            texture.create_view(&TextureViewDescriptor {
                base_mip_level: level,
                mip_level_count: Some(1),
                ..Default::default()
            })
        };
        let mut stage =
            |pipe: &ComputePipeline, level: u32, bindings: &[(u32, BindingResource)]| {
                let entries = bindings
                    .iter()
                    .map(|(binding, r)| BindGroupEntry {
                        binding: *binding,
                        resource: r.clone(),
                    })
                    .collect::<Vec<_>>();
                let bindings = d.create_bind_group(&BindGroupDescriptor {
                    label: Some("Diffuse light inputs"),
                    layout: &pipe.get_bind_group_layout(0),
                    entries: &entries,
                });
                let grid = crate::lighting::SIZE.map(|v| (v >> level).div_ceil(4));
                stages.push(Stage {
                    pipeline: pipe.clone(),
                    bindings,
                    grid,
                });
            };
        use BindingResource::{Sampler, TextureView as View};
        stage(
            &inject,
            0,
            &[
                (0, View(&raw)),
                (1, View(&slice(&direct, 0))),
                (3, View(sun)),
                (4, View(sky)),
                (5, uniform.as_entire_binding()),
            ],
        );
        for field in [&direct, &bounced] {
            for level in 1..LEVELS {
                stage(
                    &merge,
                    level,
                    &[
                        (0, View(&slice(field, level - 1))),
                        (1, View(&slice(field, level))),
                    ],
                );
            }
            let mipmaps = field.create_view(&Default::default());
            if field == &direct {
                stage(
                    &bounce,
                    0,
                    &[
                        (0, View(&mipmaps)),
                        (1, View(&slice(&bounced, 0))),
                        (2, Sampler(clamp)),
                        (6, View(&raw)),
                    ],
                );
            } else {
                stage(
                    &gather,
                    0,
                    &[(0, View(&mipmaps)), (1, View(&probes)), (2, Sampler(clamp))],
                );
            }
        }
        (Self { stages }, probes)
    }

    pub fn bake(self, enc: &mut CommandEncoder) {
        for Stage {
            pipeline,
            bindings,
            grid: [x, y, z],
        } in self.stages
        {
            let mut pass = enc.begin_compute_pass(&Default::default());
            pass.set_pipeline(&pipeline);
            pass.set_bind_group(0, &bindings, &[]);
            pass.dispatch_workgroups(x, y, z);
        }
    }
}
