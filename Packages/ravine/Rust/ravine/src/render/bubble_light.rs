//! Light transport in the submerged plume. Keep the pressure solver
//! independent of the finer optical grid, even when it is off screen.
use super::*;

pub(super) const HEIGHT: u32 = 80;
pub(super) struct BubbleLight {
    area: Buffer,
    deposit: ComputePipeline,
    particles: BindGroup,
    illuminate: ComputePipeline,
    light: BindGroup,
    density: BindGroup,
}

impl BubbleLight {
    pub fn new(
        d: &Device,
        inputs: &WaterInputs,
        bubbles: &Buffer,
        state: &TextureView,
        output: &TextureView,
    ) -> Self {
        let area = d.create_buffer(&BufferDescriptor {
            label: Some("Bubble projected area"),
            size: u64::from(128 * HEIGHT * 120) * 4,
            usage: BufferUsages::STORAGE | BufferUsages::COPY_DST,
            mapped_at_creation: false,
        });
        let module = shader(
            d,
            &[
                COMMON,
                ENV,
                SHEET,
                GAS,
                include_str!("../../shaders/bubble_light.wgsl"),
            ],
        );
        let compute = |name| {
            d.create_compute_pipeline(&ComputePipelineDescriptor {
                label: Some(name),
                layout: None,
                entry_point: Some(name),
                module: &module,
                compilation_options: Default::default(),
                cache: None,
            })
        };
        let deposit = compute("interceptLight");
        let illuminate = compute("bubbleLight");
        let bindings =
            |pipeline: &ComputePipeline, slot, start, resources: [BindingResource; 2]| {
                d.create_bind_group(&BindGroupDescriptor {
                    label: Some("Bubble scattering"),
                    layout: &pipeline.get_bind_group_layout(slot),
                    entries: &[
                        BindGroupEntry {
                            binding: start,
                            resource: resources[0].clone(),
                        },
                        BindGroupEntry {
                            binding: start + 1,
                            resource: resources[1].clone(),
                        },
                    ],
                })
            };
        let particles = bindings(
            &deposit,
            0,
            1,
            [bubbles.as_entire_binding(), area.as_entire_binding()],
        );
        let light = bindings(
            &illuminate,
            0,
            2,
            [
                area.as_entire_binding(),
                BindingResource::TextureView(output),
            ],
        );
        let density = bindings(
            &illuminate,
            1,
            5,
            [
                BindingResource::Sampler(inputs.clamp),
                BindingResource::TextureView(state),
            ],
        );
        Self {
            area,
            deposit,
            particles,
            illuminate,
            light,
            density,
        }
    }

    pub fn scatter(&self, enc: &mut CommandEncoder) {
        enc.clear_buffer(&self.area, 0, None);
        let mut pass = enc.begin_compute_pass(&Default::default());
        pass.set_pipeline(&self.deposit);
        pass.set_bind_group(0, &self.particles, &[]);
        pass.dispatch_workgroups(aeration::BUBBLES.div_ceil(128), 1, 1);
        pass.set_pipeline(&self.illuminate);
        pass.set_bind_group(0, &self.light, &[]);
        pass.set_bind_group(1, &self.density, &[]);
        pass.dispatch_workgroups(128 / 8, 120 / 4, 1);
    }
}
