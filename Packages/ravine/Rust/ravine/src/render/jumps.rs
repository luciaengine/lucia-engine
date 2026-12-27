//! Short flights of spray ejected by breaking waves at the two inlets.
use super::*;
use std::ops::Range;

pub(super) const RAPIDS: Range<u32> = 71800..81000;
pub(super) const FEEDER: Range<u32> = RAPIDS.end..84200;
const COUNT: u32 = FEEDER.end - RAPIDS.start;

pub(super) struct Jumps {
    kernel: ComputePipeline,
    motion: BindGroup,
    water: BindGroup,
    pub drops: Buffer,
}

impl Jumps {
    pub fn new(d: &Device, inputs: &WaterInputs) -> Self {
        let drops = d.create_buffer(&BufferDescriptor {
            label: Some("Breaking wave spray"),
            size: u64::from(COUNT) * u64::from(crate::hydraulics::SPRAY_STRIDE),
            usage: BufferUsages::STORAGE,
            mapped_at_creation: false,
        });
        let module = shader(
            d,
            &[COMMON, ENV, WAVES, include_str!("../../shaders/jumps.wgsl")],
        );
        let kernel = d.create_compute_pipeline(&ComputePipelineDescriptor {
            label: Some("Hydraulic jump spray"),
            layout: None,
            module: &module,
            entry_point: Some("advanceSpray"),
            compilation_options: Default::default(),
            cache: None,
        });
        let motion = group(
            d,
            &kernel.get_bind_group_layout(0),
            &[
                inputs.uniform.as_entire_binding(),
                drops.as_entire_binding(),
            ],
        );
        let water = d.create_bind_group(&BindGroupDescriptor {
            label: None,
            layout: &kernel.get_bind_group_layout(1),
            entries: &inputs.entries(),
        });
        Self {
            kernel,
            motion,
            water,
            drops,
        }
    }

    pub fn advance(&self, enc: &mut CommandEncoder) {
        let mut pass = enc.begin_compute_pass(&Default::default());
        pass.set_pipeline(&self.kernel);
        pass.set_bind_group(0, &self.motion, &[]);
        pass.set_bind_group(1, &self.water, &[]);
        pass.dispatch_workgroups(COUNT.div_ceil(128), 1, 1);
    }
}
