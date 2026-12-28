use super::*;

const WIDTH: u32 = 384;
const DEPTH: u32 = 16;
const CASCADES: u32 = 2;

struct Stage {
    program: ComputePipeline,
    globals: BindGroup,
    waves: BindGroup,
}
impl Stage {
    fn new(
        d: &Device,
        shader: &ShaderModule,
        inputs: &WaterInputs,
        energy: &Buffer,
        output: Option<&TextureView>,
        entry: &str,
    ) -> Self {
        let program = d.create_compute_pipeline(&ComputePipelineDescriptor {
            label: Some(entry),
            layout: None,
            module: shader,
            entry_point: Some(entry),
            compilation_options: Default::default(),
            cache: None,
        });
        let globals = group(
            d,
            &program.get_bind_group_layout(0),
            &[inputs.uniform.as_entire_binding()],
        );
        let mut entries = inputs.entries().to_vec();
        if let Some(view) = output {
            entries.push(BindGroupEntry {
                binding: 12,
                resource: BindingResource::TextureView(view),
            });
        }
        entries.push(BindGroupEntry {
            binding: 13,
            resource: energy.as_entire_binding(),
        });
        let waves = d.create_bind_group(&BindGroupDescriptor {
            label: Some("Refracting surface"),
            layout: &program.get_bind_group_layout(1),
            entries: &entries,
        });
        Self {
            program,
            globals,
            waves,
        }
    }
    fn run(&self, pass: &mut ComputePass, x: u32, y: u32, z: u32) {
        pass.set_pipeline(&self.program);
        pass.set_bind_group(0, &self.globals, &[]);
        pass.set_bind_group(1, &self.waves, &[]);
        pass.dispatch_workgroups(x, y, z);
    }
}
pub(super) struct LightFocus {
    packets: Buffer,
    emit: Stage,
    resolve: Stage,
}
impl LightFocus {
    pub(super) fn new(d: &Device, inputs: &WaterInputs) -> (Self, TextureView) {
        let output = d
            .create_texture(&TextureDescriptor {
                label: Some("Refracted sunlight"),
                size: Extent3d {
                    // The left strip carries ray differentials. Sixteen
                    // sheared depth planes occupy four RGBA tiles.
                    width: 256 + 2 * WIDTH,
                    height: CASCADES * 2 * WIDTH,
                    depth_or_array_layers: 1,
                },
                mip_level_count: 1,
                sample_count: 1,
                dimension: TextureDimension::D2,
                format: HDR,
                usage: TextureUsages::STORAGE_BINDING | TextureUsages::TEXTURE_BINDING,
                view_formats: &[],
                texture_binding_view_dimension: None,
            })
            .create_view(&Default::default());
        let packets = d.create_buffer(&BufferDescriptor {
            label: Some("Caustic energy"),
            size: u64::from(WIDTH * WIDTH * DEPTH * CASCADES * 4),
            usage: BufferUsages::STORAGE | BufferUsages::COPY_DST,
            mapped_at_creation: false,
        });
        let module = shader(
            d,
            &[
                COMMON,
                ENV,
                WAVES,
                include_str!("../../shaders/caustics.wgsl"),
            ],
        );
        let emit = Stage::new(d, &module, inputs, &packets, None, "deposit");
        let resolve = Stage::new(d, &module, inputs, &packets, Some(&output), "focus");
        (
            Self {
                packets,
                emit,
                resolve,
            },
            output,
        )
    }

    pub(super) fn trace(&self, enc: &mut CommandEncoder) {
        enc.clear_buffer(&self.packets, 0, None);
        let mut pass = enc.begin_compute_pass(&Default::default());
        self.emit
            .run(&mut pass, WIDTH * 2 / 8, WIDTH * 2 / 8, CASCADES);
        self.resolve.run(
            &mut pass,
            (256 + 2 * WIDTH) / 16,
            CASCADES * 2 * WIDTH / 8,
            1,
        );
    }
}
