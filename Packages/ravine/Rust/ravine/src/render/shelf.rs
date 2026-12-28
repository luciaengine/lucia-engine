use super::*;
use crate::shelf::{SHAPE, shelf};

pub(super) const OFFSET: u32 = rings::OFFSET + rings::SIZE.height;
pub(super) const HEIGHT: u32 = SHAPE[1];
const SIZE: Extent3d = Extent3d {
    width: SHAPE[0],
    height: HEIGHT,
    depth_or_array_layers: 1,
};

/// Dispersion and diffraction between the riffles and the rocky spit.
pub(super) struct Shelf {
    program: ComputePipeline,
    bindings: [BindGroup; 2],
    waves: [Texture; 2],
    current: usize,
}

impl Shelf {
    pub fn new(d: &Device, q: &Queue, rock: &crate::geology::Stone, atlas: &Texture) -> Self {
        let field = d.create_buffer_init(&util::BufferInitDescriptor {
            label: Some("Wave speeds and submerged faces"),
            contents: bytemuck::cast_slice(&shelf(rock)),
            usage: BufferUsages::STORAGE,
        });
        let program = d.create_compute_pipeline(&ComputePipelineDescriptor {
            label: Some("Ripples over the shelf"),
            layout: None,
            module: &shader(d, &[include_str!("../../shaders/shelf.wgsl")]),
            entry_point: Some("propagate"),
            compilation_options: Default::default(),
            cache: None,
        });
        let waves: [Texture; 2] = std::array::from_fn(|_| {
            d.create_texture(&TextureDescriptor {
                label: Some("Height and vertical velocity"),
                size: SIZE,
                mip_level_count: 1,
                sample_count: 1,
                dimension: TextureDimension::D2,
                format: HDR,
                usage: TextureUsages::TEXTURE_BINDING
                    | TextureUsages::STORAGE_BINDING
                    | TextureUsages::COPY_SRC,
                view_formats: &[],
                texture_binding_view_dimension: None,
            })
        });
        let views = waves.each_ref().map(|t| t.create_view(&Default::default()));
        let layout = program.get_bind_group_layout(0);
        let bindings = std::array::from_fn(|i| {
            group(
                d,
                &layout,
                &[
                    field.as_entire_binding(),
                    BindingResource::TextureView(&views[i]),
                    BindingResource::TextureView(&views[i ^ 1]),
                ],
            )
        });
        let mut field = Self {
            program,
            bindings,
            waves,
            current: 0,
        };
        // Give the slower packet time to reach the rocks and return.
        // Split the initial propagation into separate submissions.
        for _ in 0..6 {
            let mut enc = d.create_command_encoder(&Default::default());
            field.advance(&mut enc, atlas, 240);
            q.submit([enc.finish()]);
        }
        field
    }
    pub fn advance(&mut self, enc: &mut CommandEncoder, atlas: &Texture, steps: usize) {
        {
            let mut pass = enc.begin_compute_pass(&Default::default());
            pass.set_pipeline(&self.program);
            for _ in 0..steps {
                pass.set_bind_group(0, &self.bindings[self.current], &[]);
                pass.dispatch_workgroups(SIZE.width / 8, SIZE.height / 8, 1);
                self.current ^= 1;
            }
        }
        let mut out = atlas.as_image_copy();
        out.origin.y = OFFSET;
        enc.copy_texture_to_texture(self.waves[self.current].as_image_copy(), out, SIZE);
    }
}
