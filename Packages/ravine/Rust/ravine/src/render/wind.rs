//! Per-frame canopy displacement. Retain the previous field so the
//! temporal pass follows a blade back to its own earlier position.
use super::*;
use crate::{geology::Stone, shelter};

pub(super) struct Wind {
    state: TextureView,
    prior: TextureView,
    interpolate: Sampler,
    inputs: BindGroup,
    solve: ComputePipeline,
    time: Option<f32>,
}

impl Wind {
    pub(super) fn layout(d: &Device) -> BindGroupLayout {
        let volume = BindingType::Texture {
            sample_type: TextureSampleType::Float { filterable: true },
            view_dimension: TextureViewDimension::D3,
            multisampled: false,
        };
        let types = [
            BindingType::Buffer {
                ty: BufferBindingType::Uniform,
                has_dynamic_offset: false,
                min_binding_size: None,
            },
            volume,
            volume,
            BindingType::Sampler(SamplerBindingType::Filtering),
        ];
        let entries = std::array::from_fn::<_, 4, _>(|i| BindGroupLayoutEntry {
            binding: i as u32,
            visibility: if i == 0 {
                ShaderStages::VERTEX_FRAGMENT
            } else {
                ShaderStages::VERTEX
            },
            ty: types[i],
            count: None,
        });
        d.create_bind_group_layout(&BindGroupLayoutDescriptor {
            label: Some("Frame and wind"),
            entries: &entries,
        })
    }

    pub(super) fn new(d: &Device, q: &Queue, frame: &Buffer, stone: &Stone, timber: &Mesh) -> Self {
        let [width, height, depth_or_array_layers] = shelter::SIZE;
        let mut desc = TextureDescriptor {
            label: Some("Topography, lee, wood and free height"),
            size: Extent3d {
                width,
                height,
                depth_or_array_layers,
            },
            mip_level_count: 1,
            sample_count: 1,
            dimension: TextureDimension::D3,
            format: Format::Rgba8Unorm,
            usage: TextureUsages::TEXTURE_BINDING,
            view_formats: &[],
            texture_binding_view_dimension: None,
        };
        let site = d
            .create_texture_with_data(
                q,
                &desc,
                util::TextureDataOrder::LayerMajor,
                bytemuck::cast_slice(&shelter::survey(stone, timber)),
            )
            .create_view(&Default::default());
        let interpolate = d.create_sampler(&SamplerDescriptor {
            mag_filter: FilterMode::Linear,
            min_filter: FilterMode::Linear,
            ..Default::default()
        });
        desc.label = Some("Trunk displacement and leaf loading");
        desc.format = HDR;
        desc.usage = TextureUsages::TEXTURE_BINDING
            | TextureUsages::STORAGE_BINDING
            | TextureUsages::COPY_SRC;
        let state = d.create_texture(&desc).create_view(&Default::default());
        desc.label = Some("Previous displacement");
        desc.usage = TextureUsages::TEXTURE_BINDING | TextureUsages::COPY_DST;
        let prior = d.create_texture(&desc).create_view(&Default::default());
        let module = shader(d, &[COMMON, include_str!("../../shaders/gusts.wgsl")]);
        let solve = d.create_compute_pipeline(&ComputePipelineDescriptor {
            label: Some("Wind loading"),
            layout: None,
            module: &module,
            entry_point: Some("gusts"),
            compilation_options: Default::default(),
            cache: None,
        });
        let inputs = group(
            d,
            &solve.get_bind_group_layout(0),
            &[
                frame.as_entire_binding(),
                BindingResource::TextureView(&site),
                BindingResource::TextureView(&state),
            ],
        );
        Self {
            state,
            prior,
            interpolate,
            inputs,
            solve,
            time: None,
        }
    }

    pub(super) fn bind(&self, d: &Device, layout: &BindGroupLayout, frame: &Buffer) -> BindGroup {
        group(
            d,
            layout,
            &[
                frame.as_entire_binding(),
                BindingResource::TextureView(&self.state),
                BindingResource::TextureView(&self.prior),
                BindingResource::Sampler(&self.interpolate),
            ],
        )
    }

    pub(super) fn update(&mut self, enc: &mut CommandEncoder, time: f32) -> bool {
        if self.time == Some(time) {
            return false;
        }
        if self.time.replace(time).is_some() {
            let from = self.state.texture();
            let to = self.prior.texture();
            enc.copy_texture_to_texture(from.as_image_copy(), to.as_image_copy(), from.size());
        }
        let mut pass = enc.begin_compute_pass(&Default::default());
        pass.set_pipeline(&self.solve);
        pass.set_bind_group(0, &self.inputs, &[]);
        let [w, h, z] = shelter::SIZE;
        pass.dispatch_workgroups(w.div_ceil(4), h.div_ceil(4), z.div_ceil(4));
        true
    }
}
