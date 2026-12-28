//! A local, high-resolution surface field for the gravity-capillary
//! waves radiated by falling drops. The solver and the spray render
//! pass evaluate exactly the same ballistic paths.
use super::*;

pub(super) const OFFSET: u32 = radiance::HEIGHT;
pub(super) const SIZE: Extent3d = Extent3d {
    width: 1536,
    // The impact bowl is 6 x 5 m. Beneath it are two 3 x 4 m
    // patches where groundwater drips into the pool.
    height: 2304,
    depth_or_array_layers: 1,
};

fn impulse(d: &Device, q: &Queue) -> TextureView {
    let basis = d.create_buffer(&BufferDescriptor {
        label: Some("Circular wave modes"),
        size: 192 * 384 * 16,
        usage: BufferUsages::STORAGE,
        mapped_at_creation: false,
    });
    let table = d
        .create_texture(&TextureDescriptor {
            label: Some("Impact response by age and radius"),
            size: Extent3d {
                width: 288,
                height: 384,
                depth_or_array_layers: 1,
            },
            dimension: TextureDimension::D2,
            format: HDR,
            mip_level_count: 1,
            sample_count: 1,
            usage: TextureUsages::STORAGE_BINDING | TextureUsages::TEXTURE_BINDING,
            view_formats: &[],
            texture_binding_view_dimension: None,
        })
        .create_view(&Default::default());
    let module = shader(d, &[include_str!("../../shaders/impulse.wgsl")]);
    let mut enc = d.create_command_encoder(&Default::default());
    for (name, width) in [("modes", 192), ("integrate", 288)] {
        let pipeline = d.create_compute_pipeline(&ComputePipelineDescriptor {
            label: Some(name),
            layout: None,
            entry_point: Some(name),
            module: &module,
            compilation_options: Default::default(),
            cache: None,
        });
        let mut inputs = vec![basis.as_entire_binding()];
        if name == "integrate" {
            inputs.push(BindingResource::TextureView(&table));
        }
        let resources = group(d, &pipeline.get_bind_group_layout(0), &inputs);
        let mut pass = enc.begin_compute_pass(&Default::default());
        pass.set_pipeline(&pipeline);
        pass.set_bind_group(0, &resources, &[]);
        pass.dispatch_workgroups(width / 8, 384 / 8, 1);
    }
    q.submit([enc.finish()]);
    table
}

pub(super) struct Rings {
    pipeline: RenderPipeline,
    global: BindGroup,
    inputs: BindGroup,
    field: TextureView,
}

impl Rings {
    pub fn new(
        d: &Device,
        q: &Queue,
        water: &WaterInputs,
        seeps: &Buffer,
        flights: &Buffer,
    ) -> Self {
        let table = impulse(d, q);
        let field = d
            .create_texture(&TextureDescriptor {
                label: Some("Ripples from falling drops"),
                size: SIZE,
                dimension: TextureDimension::D2,
                format: HDR,
                mip_level_count: 1,
                sample_count: 1,
                usage: TextureUsages::RENDER_ATTACHMENT | TextureUsages::COPY_SRC,
                view_formats: &[],
                texture_binding_view_dimension: None,
            })
            .create_view(&Default::default());
        let module = shader(
            d,
            &[
                COMMON,
                ENV,
                FLIGHT,
                include_str!("../../shaders/rings.wgsl"),
            ],
        );
        let sum = BlendComponent {
            src_factor: BlendFactor::One,
            dst_factor: BlendFactor::One,
            operation: BlendOperation::Add,
        };
        let pipeline = d.create_render_pipeline(&RenderPipelineDescriptor {
            label: Some("Superpose circular surface waves"),
            layout: None,
            vertex: VertexState {
                module: &module,
                entry_point: Some("release"),
                buffers: &[],
                compilation_options: Default::default(),
            },
            fragment: Some(FragmentState {
                module: &module,
                entry_point: Some("ringWave"),
                compilation_options: Default::default(),
                targets: &[Some(ColorTargetState {
                    format: HDR,
                    blend: Some(BlendState {
                        color: sum,
                        alpha: sum,
                    }),
                    write_mask: ColorWrites::ALL,
                })],
            }),
            primitive: Default::default(),
            depth_stencil: None,
            multisample: Default::default(),
            multiview_mask: None,
            cache: None,
        });
        let global = group(
            d,
            &pipeline.get_bind_group_layout(0),
            &[water.uniform.as_entire_binding()],
        );
        let inputs = d.create_bind_group(&BindGroupDescriptor {
            label: Some("Drip sites and wave impulse"),
            layout: &pipeline.get_bind_group_layout(1),
            entries: &[
                BindGroupEntry {
                    binding: 5,
                    resource: BindingResource::Sampler(water.clamp),
                },
                BindGroupEntry {
                    binding: 10,
                    resource: BindingResource::TextureView(water.current),
                },
                BindGroupEntry {
                    binding: 12,
                    resource: seeps.as_entire_binding(),
                },
                BindGroupEntry {
                    binding: 14,
                    resource: flights.as_entire_binding(),
                },
                BindGroupEntry {
                    binding: 15,
                    resource: BindingResource::TextureView(&table),
                },
            ],
        });
        Self {
            pipeline,
            global,
            inputs,
            field,
        }
    }
    pub fn disturb(&self, enc: &mut CommandEncoder, atlas: &Texture, seeps: u32) {
        {
            let mut pass = begin(enc, Some(&self.field), None);
            pass.set_pipeline(&self.pipeline);
            pass.set_bind_group(0, &self.global, &[]);
            pass.set_bind_group(1, &self.inputs, &[]);
            pass.draw(0..6, 0..crate::contacts::COUNT + seeps);
        }
        let mut dst = atlas.as_image_copy();
        dst.origin = Origin3d {
            x: radiance::OFFSET,
            y: OFFSET,
            z: 0,
        };
        enc.copy_texture_to_texture(self.field.texture().as_image_copy(), dst, SIZE);
    }
}
