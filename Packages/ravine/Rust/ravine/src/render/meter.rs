use super::*;

pub(super) struct Meter {
    pipeline: ComputePipeline,
    elapsed: Buffer,
    pub value: Buffer,
}
impl Meter {
    pub fn new(device: &Device) -> Self {
        let module = shader(device, &[include_str!("../../shaders/meter.wgsl")]);
        let pipeline = device.create_compute_pipeline(&ComputePipelineDescriptor {
            label: Some("Center-weighted exposure"),
            layout: None,
            module: &module,
            entry_point: Some("meter"),
            compilation_options: Default::default(),
            cache: None,
        });
        let allocate = |usage| {
            device.create_buffer(&BufferDescriptor {
                label: Some("Light meter"),
                size: 16,
                usage: BufferUsages::UNIFORM | BufferUsages::COPY_DST | usage,
                mapped_at_creation: false,
            })
        };
        Self {
            pipeline,
            elapsed: allocate(BufferUsages::empty()),
            value: allocate(BufferUsages::STORAGE),
        }
    }
    pub fn input(&self, d: &Device, frame: &TextureView) -> BindGroup {
        group(
            d,
            &self.pipeline.get_bind_group_layout(0),
            &[
                BindingResource::TextureView(frame),
                self.elapsed.as_entire_binding(),
                self.value.as_entire_binding(),
            ],
        )
    }
    pub fn measure(&self, queue: &Queue, encoder: &mut CommandEncoder, input: &BindGroup, dt: f32) {
        queue.write_buffer(&self.elapsed, 0, bytemuck::bytes_of(&dt));
        let mut pass = encoder.begin_compute_pass(&Default::default());
        pass.set_pipeline(&self.pipeline);
        pass.set_bind_group(0, input, &[]);
        pass.dispatch_workgroups(1, 1, 1);
    }
}
