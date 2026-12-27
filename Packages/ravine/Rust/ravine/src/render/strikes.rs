//! Intersections for spray ejected from the pool. Reuse the result in
//! the ring solver and in the particle pass.
use super::*;
use crate::contacts;

pub(super) struct Strikes {
    pipe: ComputePipeline,
    input: BindGroup,
    pub tree: Buffer,
    pub flights: Buffer,
}
impl Strikes {
    pub fn new(d: &Device, uniform: &Buffer, rock: &Mesh) -> Self {
        let faces = contacts::build(rock);
        let tree = d.create_buffer_init(&util::BufferInitDescriptor {
            label: Some("Overhang triangles"),
            contents: bytemuck::cast_slice(&faces),
            usage: BufferUsages::STORAGE,
        });
        let flights = d.create_buffer(&BufferDescriptor {
            label: Some("Splash flights"),
            size: u64::from(contacts::COUNT) * u64::from(contacts::STRIDE),
            usage: BufferUsages::STORAGE,
            mapped_at_creation: false,
        });
        let src = shader(
            d,
            &[
                COMMON,
                include_str!("../../shaders/contacts.wgsl"),
                include_str!("../../shaders/cliff.wgsl"),
                include_str!("../../shaders/strikes.wgsl"),
            ],
        );
        let pipe = d.create_compute_pipeline(&ComputePipelineDescriptor {
            label: Some("First contact with the wet cliff"),
            layout: None,
            module: &src,
            entry_point: Some("collide"),
            compilation_options: Default::default(),
            cache: None,
        });
        let input = group(
            d,
            &pipe.get_bind_group_layout(0),
            &[
                uniform.as_entire_binding(),
                tree.as_entire_binding(),
                flights.as_entire_binding(),
            ],
        );
        Self {
            pipe,
            input,
            tree,
            flights,
        }
    }
    pub fn advance(&self, enc: &mut CommandEncoder) {
        let mut pass = enc.begin_compute_pass(&ComputePassDescriptor::default());
        pass.set_pipeline(&self.pipe);
        pass.set_bind_group(0, &self.input, &[]);
        pass.dispatch_workgroups(contacts::COUNT.div_ceil(64), 1, 1);
    }
}
