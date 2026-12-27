//! Sort projected gas inclusions for alpha compositing. The indirect
//! command and instance stream share one buffer throughout the frame.
use super::*;

const HISTOGRAM: u64 = 4096 * 4;

pub(super) struct BubbleOrder {
    scratch: Buffer,
    sorted: Buffer,
    stages: [(ComputePipeline, BindGroup); 3],
}

impl BubbleOrder {
    pub fn new(d: &Device, uniform: &Buffer, bubbles: &Buffer) -> Self {
        let count = u64::from(aeration::BUBBLES);
        let scratch = d.create_buffer(&BufferDescriptor {
            label: Some("Bubble distance bins"),
            size: HISTOGRAM + 8 * count,
            usage: BufferUsages::STORAGE | BufferUsages::COPY_DST,
            mapped_at_creation: false,
        });
        let sorted = d.create_buffer(&BufferDescriptor {
            label: Some("Bubble draw order"),
            size: 16 + 4 * count,
            usage: BufferUsages::STORAGE | BufferUsages::VERTEX | BufferUsages::INDIRECT,
            mapped_at_creation: false,
        });
        let module = shader(d, &[COMMON, GAS, include_str!("../../shaders/order.wgsl")]);
        let stages = ["binGas", "scanGas", "scatterGas"].map(|name| {
            let pipeline = d.create_compute_pipeline(&ComputePipelineDescriptor {
                label: Some(name),
                layout: None,
                entry_point: Some(name),
                module: &module,
                compilation_options: Default::default(),
                cache: None,
            });
            fn binding(binding: u32, buffer: &Buffer) -> BindGroupEntry<'_> {
                BindGroupEntry {
                    binding,
                    resource: buffer.as_entire_binding(),
                }
            }
            let bins = binding(1, &scratch);
            let entries = if name == "binGas" {
                vec![binding(0, uniform), bins, binding(3, bubbles)]
            } else {
                vec![bins, binding(2, &sorted)]
            };
            let group = d.create_bind_group(&BindGroupDescriptor {
                label: Some(name),
                layout: &pipeline.get_bind_group_layout(0),
                entries: &entries,
            });
            (pipeline, group)
        });
        Self {
            scratch,
            sorted,
            stages,
        }
    }

    pub fn sort(&self, enc: &mut CommandEncoder) {
        enc.clear_buffer(&self.scratch, 0, Some(HISTOGRAM));
        let mut pass = enc.begin_compute_pass(&ComputePassDescriptor::default());
        let count = aeration::BUBBLES.div_ceil(128);
        for ((pipe, group), n) in self.stages.iter().zip([count, 1, count]) {
            pass.set_pipeline(pipe);
            pass.set_bind_group(0, group, &[]);
            pass.dispatch_workgroups(n, 1, 1);
        }
    }

    pub fn draw(&self, pass: &mut RenderPass) {
        pass.set_vertex_buffer(0, self.sorted.slice(16..));
        pass.draw_indirect(&self.sorted, 0);
    }
}
