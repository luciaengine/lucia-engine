use super::*;

/// A deep shadow map along the dominant sky light and a momentum map
/// across the moving air-water interface, from the same falling parcels.
pub(super) struct Opacity {
    mass: Buffer,
    count: u32,
    descending: u32,
    transfer: Buffer,
    landing: Texture,
    deposit: ComputePipeline,
    transmit: ComputePipeline,
    spread: ComputePipeline,
    globals: BindGroup,
    flow: BindGroup,
    rays: BindGroup,
    footprint: BindGroup,
    loft: ComputePipeline,
    origins: BindGroup,
    splashes: BindGroup,
    lighting: ComputePipeline,
    overhead: BindGroup,
}
impl Opacity {
    pub fn new(
        d: &Device,
        inputs: &WaterInputs,
        curtain: &Mesh,
        jets: &Mesh,
    ) -> (Self, TextureView) {
        let mut particles: Vec<_> = crate::water::parcels(curtain, jets).collect();
        // The last fifth of a second can hit a wave crest. Process just
        // this prefix for the pressure map when the fall is out of sight.
        const APPROACH: u16 = (65535. * 3.8 / 4.1) as u16;
        particles.sort_unstable_by_key(|v| v.vertex.uv[1] < APPROACH);
        let descending = particles.partition_point(|v| v.vertex.uv[1] >= APPROACH) as u32;
        let count = particles.len() as u32;
        let parcels = d.create_buffer_init(&util::BufferInitDescriptor {
            label: Some("Discharge parcels"),
            contents: bytemuck::cast_slice(&particles),
            usage: BufferUsages::STORAGE,
        });
        // Pack the aerial maps side by side and the underwater volume
        // below them. The two air grids share their scratch buffer.
        let size = Extent3d {
            width: 128,
            height: 192 + super::bubble_light::HEIGHT,
            depth_or_array_layers: 128,
        };
        let mass = d.create_buffer(&BufferDescriptor {
            label: Some("Water volume per cell"),
            size: u64::from(size.width / 2 * 192 * size.depth_or_array_layers) * 4,
            usage: BufferUsages::STORAGE | BufferUsages::COPY_DST,
            mapped_at_creation: false,
        });
        let transfer = d.create_buffer(&BufferDescriptor {
            label: Some("Discharge and momentum at impact"),
            size: 64 * 64 * 16,
            usage: BufferUsages::STORAGE | BufferUsages::COPY_DST,
            mapped_at_creation: false,
        });
        let landing = d.create_texture(&TextureDescriptor {
            label: Some("Plunging water footprint"),
            size: Extent3d {
                width: 64,
                height: 64,
                depth_or_array_layers: 1,
            },
            dimension: TextureDimension::D2,
            format: HDR,
            mip_level_count: 1,
            sample_count: 1,
            usage: TextureUsages::STORAGE_BINDING | TextureUsages::COPY_SRC,
            view_formats: &[],
            texture_binding_view_dimension: None,
        });
        let output = d
            .create_texture(&TextureDescriptor {
                label: Some("Light transmission through water"),
                size,
                dimension: TextureDimension::D3,
                format: Format::Rgba8Unorm,
                mip_level_count: 1,
                sample_count: 1,
                usage: TextureUsages::STORAGE_BINDING | TextureUsages::TEXTURE_BINDING,
                view_formats: &[],
                texture_binding_view_dimension: None,
            })
            .create_view(&Default::default());
        let module = shader(
            d,
            &[
                COMMON,
                ENV,
                SHEET,
                include_str!("../../shaders/opacity.wgsl"),
            ],
        );
        let make = |name| {
            d.create_compute_pipeline(&ComputePipelineDescriptor {
                label: Some(name),
                entry_point: Some(name),
                layout: None,
                module: &module,
                compilation_options: Default::default(),
                cache: None,
            })
        };
        let deposit = make("deposit");
        let globals = group(
            d,
            &deposit.get_bind_group_layout(0),
            &[inputs.uniform.as_entire_binding()],
        );
        let mut entries = inputs.entries().to_vec();
        entries.extend([
            BindGroupEntry {
                binding: 11,
                resource: parcels.as_entire_binding(),
            },
            BindGroupEntry {
                binding: 12,
                resource: mass.as_entire_binding(),
            },
            BindGroupEntry {
                binding: 13,
                resource: transfer.as_entire_binding(),
            },
        ]);
        let flow = d.create_bind_group(&BindGroupDescriptor {
            label: Some("Spill sample points"),
            layout: &deposit.get_bind_group_layout(1),
            entries: &entries,
        });
        let transmit = make("transmit");
        let spread = make("spread");
        let footprint = d.create_bind_group(&BindGroupDescriptor {
            label: Some("Momentum deposited at the pool surface"),
            layout: &spread.get_bind_group_layout(0),
            entries: &[
                BindGroupEntry {
                    binding: 3,
                    resource: transfer.as_entire_binding(),
                },
                BindGroupEntry {
                    binding: 4,
                    resource: BindingResource::TextureView(
                        &landing.create_view(&Default::default()),
                    ),
                },
            ],
        });
        let columns = |pipeline: &ComputePipeline| {
            d.create_bind_group(&BindGroupDescriptor {
                label: Some("Transmission columns"),
                layout: &pipeline.get_bind_group_layout(0),
                entries: &[
                    BindGroupEntry {
                        binding: 1,
                        resource: mass.as_entire_binding(),
                    },
                    BindGroupEntry {
                        binding: 2,
                        resource: BindingResource::TextureView(&output),
                    },
                ],
            })
        };
        let rays = columns(&transmit);
        let loft = make("loft");
        let origins = group(
            d,
            &loft.get_bind_group_layout(0),
            &[inputs.uniform.as_entire_binding()],
        );
        let mut spray = inputs.entries().to_vec();
        spray.push(BindGroupEntry {
            binding: 12,
            resource: mass.as_entire_binding(),
        });
        let splashes = d.create_bind_group(&BindGroupDescriptor {
            label: Some("Returning sheet samples"),
            layout: &loft.get_bind_group_layout(1),
            entries: &spray,
        });
        let lighting = make("overhead");
        let overhead = columns(&lighting);
        (
            Self {
                mass,
                count,
                descending,
                transfer,
                landing,
                deposit,
                transmit,
                spread,
                globals,
                flow,
                rays,
                footprint,
                loft,
                origins,
                splashes,
                lighting,
                overhead,
            },
            output,
        )
    }
    pub fn trace(&self, enc: &mut CommandEncoder, atlas: &Texture, visible: bool) {
        enc.clear_buffer(&self.mass, 0, None);
        enc.clear_buffer(&self.transfer, 0, None);
        let mut pass = enc.begin_compute_pass(&Default::default());
        pass.set_pipeline(&self.deposit);
        pass.set_bind_group(0, &self.globals, &[]);
        pass.set_bind_group(1, &self.flow, &[]);
        let count = if visible { self.count } else { self.descending };
        pass.dispatch_workgroups(count.div_ceil(128), 1, 1);
        pass.set_pipeline(&self.spread);
        pass.set_bind_group(0, &self.footprint, &[]);
        pass.dispatch_workgroups(8, 8, 1);
        if visible {
            pass.set_pipeline(&self.transmit);
            pass.set_bind_group(0, &self.rays, &[]);
            pass.dispatch_workgroups(8, 48, 1);
        }
        drop(pass);
        let mut output = atlas.as_image_copy();
        output.origin = Origin3d {
            x: 384,
            y: crate::hydraulics::LENGTH,
            z: 0,
        };
        enc.copy_texture_to_texture(self.landing.as_image_copy(), output, self.landing.size());
    }
    // The impact has been solved. Cast the light through the fans
    // launched by this wave and by earlier waves still in flight.
    pub fn illuminate_splashes(&self, enc: &mut CommandEncoder) {
        enc.clear_buffer(&self.mass, 0, None);
        let mut pass = enc.begin_compute_pass(&Default::default());
        pass.set_pipeline(&self.loft);
        pass.set_bind_group(0, &self.origins, &[]);
        pass.set_bind_group(1, &self.splashes, &[]);
        pass.dispatch_workgroups(4, 5, 127);
        pass.set_pipeline(&self.lighting);
        pass.set_bind_group(0, &self.overhead, &[]);
        pass.dispatch_workgroups(24, 16, 1);
    }
}
