use super::*;
use crate::lens::Port;

const WIDTH: u32 = 160;
const HEIGHT: u32 = 96;

/// A separate surface for mobile water on the lens. It survives a
/// resolution change, and is dormant whenever the port is dry.
pub(super) struct Wash {
    pipeline: ComputePipeline,
    bindings: [BindGroup; 2],
    constants: Buffer,
    pub surface: TextureView,
    pub active: bool,
}

impl Wash {
    pub fn new(device: &Device) -> Self {
        let module = shader(device, &[include_str!("../../shaders/wash.wgsl")]);
        let pipeline = device.create_compute_pipeline(&ComputePipelineDescriptor {
            label: Some("Lens drainage"),
            layout: None,
            module: &module,
            entry_point: Some("flow"),
            compilation_options: Default::default(),
            cache: None,
        });
        let constants = device.create_buffer(&BufferDescriptor {
            label: Some("Sheet impact"),
            size: 32,
            usage: BufferUsages::UNIFORM | BufferUsages::COPY_DST,
            mapped_at_creation: false,
        });
        let layers: [TextureView; 2] = std::array::from_fn(|_| {
            device
                .create_texture(&TextureDescriptor {
                    label: Some("Port film"),
                    size: Extent3d {
                        width: WIDTH,
                        height: HEIGHT,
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
                .create_view(&Default::default())
        });
        let layout = pipeline.get_bind_group_layout(0);
        let bindings = std::array::from_fn(|i| {
            group(
                device,
                &layout,
                &[
                    constants.as_entire_binding(),
                    BindingResource::TextureView(&layers[i]),
                    BindingResource::TextureView(&layers[1 - i]),
                ],
            )
        });
        let [surface, _] = layers;
        Self {
            pipeline,
            bindings,
            constants,
            surface,
            active: false,
        }
    }

    pub fn advance(
        &mut self,
        q: &Queue,
        enc: &mut CommandEncoder,
        port: &Port,
        aspect: f32,
        dt: f32,
        time: f32,
    ) {
        if port.drain <= 0. {
            self.active = false;
            return;
        }
        let steps = if dt > 0.021 {
            6
        } else if dt > 0.011 {
            4
        } else {
            2
        };
        let frame = [
            dt / steps as f32,
            aspect,
            time,
            if self.active { 1. } else { 0. },
        ];
        q.write_buffer(
            &self.constants,
            0,
            bytemuck::cast_slice(&[frame, port.inlet]),
        );
        // The first pass of a new contact ignores stale water. A pair
        // of steps always returns the result to the bound texture.
        let first = if self.active { 0 } else { steps - 1 };
        self.active = true;
        for i in first..steps {
            let mut pass = enc.begin_compute_pass(&Default::default());
            pass.set_pipeline(&self.pipeline);
            pass.set_bind_group(0, &self.bindings[i % 2], &[]);
            pass.dispatch_workgroups(WIDTH / 8, HEIGHT / 8, 1);
        }
    }
}
