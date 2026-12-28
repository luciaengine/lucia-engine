use super::*;
use crate::hydraulics::{FROTH, LENGTH, POOL, foam_banks, shoreline};

pub(super) struct Plunge {
    pool: RippleField,
    inlet: RippleField,
    foam: RippleField,
    riffles: RippleField,
    shelf: shelf::Shelf,
    bursts: RippleField,
    rims: SplashRims,
    pub(super) atlas: Texture,
    elapsed: f32,
}

/// The crown and the approaching current evolve at 120 Hz. The
/// surface foam at the plunge and in the rapids evolves at 60 Hz.
enum Region {
    Crown,
    Feeder,
    Outflow,
    Riffles,
    Splashes,
}
struct RippleField {
    program: ComputePipeline,
    global: BindGroup,
    pair: [BindGroup; 2],
    state: [Texture; 2],
    departures: Option<[Texture; 2]>,
    current: usize,
    offset: Origin3d,
}
impl Plunge {
    pub fn new(
        device: &Device,
        q: &Queue,
        inputs: &WaterInputs,
        rock: &crate::geology::Stone,
    ) -> Self {
        let shader = shader(
            device,
            &[COMMON, ENV, include_str!("../../shaders/plunge.wgsl")],
        );
        Self {
            pool: RippleField::new(device, q, inputs, &shader, Region::Crown, rock),
            inlet: RippleField::new(device, q, inputs, &shader, Region::Feeder, rock),
            foam: RippleField::new(device, q, inputs, &shader, Region::Outflow, rock),
            riffles: RippleField::new(device, q, inputs, &shader, Region::Riffles, rock),
            shelf: shelf::Shelf::new(device, q, rock, inputs.current.texture()),
            bursts: RippleField::new(device, q, inputs, &shader, Region::Splashes, rock),
            rims: SplashRims::new(device, inputs, &shader),
            atlas: inputs.current.texture().clone(),
            elapsed: 0.,
        }
    }
    pub fn advance(
        &mut self,
        enc: &mut CommandEncoder,
        dt: f32,
        jet: &opacity::Opacity,
        visible: bool,
    ) {
        self.elapsed += dt.clamp(0., 0.067);
        let steps = (self.elapsed * 60.).floor() as usize;
        self.elapsed -= steps as f32 / 60.;
        if steps > 0 {
            self.inlet.advance(enc, &self.atlas, 2 * steps);
        }
        // Use the current crest history to release the free jet, then
        // apply its arrival impulses to the previous pool surface.
        if visible || steps > 0 {
            jet.trace(enc, &self.atlas, visible);
        }
        if steps > 0 {
            self.pool.advance(enc, &self.atlas, 2 * steps);
            self.foam.advance(enc, &self.atlas, steps);
            self.riffles.advance(enc, &self.atlas, steps);
            self.shelf.advance(enc, &self.atlas, steps);
        }
        if visible {
            self.bursts.advance(enc, &self.atlas, 1);
            self.rims.trace(enc, &self.atlas);
            jet.illuminate_splashes(enc);
        }
    }
}
/// Each rebounding sheet has a free boundary. Store the trajectory
/// and its deviation from free flight in the unused rows below the foam.
struct SplashRims {
    pipeline: ComputePipeline,
    globals: BindGroup,
    waves: BindGroup,
    state: Texture,
}
const RIM_Y: u32 = LENGTH + POOL + FROTH[1];
const RIM_SIZE: Extent3d = Extent3d {
    width: 512,
    height: 384,
    depth_or_array_layers: 1,
};
const RIFFLE_Y: u32 = RIM_Y + RIM_SIZE.height;
const RIFFLE_SIZE: [u32; 2] = [480, 224];
const DEPARTURE_Y: u32 = RIFFLE_Y + RIFFLE_SIZE[1];
const _: () = assert!(
    RIM_SIZE.width <= radiance::OFFSET
        && RIFFLE_SIZE[0] <= radiance::OFFSET
        && FROTH[0] <= radiance::OFFSET
        && DEPARTURE_Y + FROTH[1] <= rings::OFFSET + rings::SIZE.height
);

impl SplashRims {
    fn new(device: &Device, inputs: &WaterInputs, module: &ShaderModule) -> Self {
        let state = device.create_texture(&TextureDescriptor {
            label: Some("Splash rim trajectories"),
            size: RIM_SIZE,
            mip_level_count: 1,
            sample_count: 1,
            dimension: TextureDimension::D2,
            format: HDR,
            usage: TextureUsages::STORAGE_BINDING | TextureUsages::COPY_SRC,
            view_formats: &[],
            texture_binding_view_dimension: None,
        });
        let pipeline = device.create_compute_pipeline(&ComputePipelineDescriptor {
            label: Some("Free surface tension"),
            layout: None,
            module,
            entry_point: Some("capillarity"),
            compilation_options: Default::default(),
            cache: None,
        });
        let globals = group(
            device,
            &pipeline.get_bind_group_layout(0),
            &[inputs.uniform.as_entire_binding()],
        );
        let output = state.create_view(&Default::default());
        let mut entries = inputs.entries().to_vec();
        entries.push(BindGroupEntry {
            binding: 12,
            resource: BindingResource::TextureView(&output),
        });
        let waves = device.create_bind_group(&BindGroupDescriptor {
            label: Some("Splash rim inputs"),
            layout: &pipeline.get_bind_group_layout(1),
            entries: &entries,
        });
        Self {
            pipeline,
            globals,
            waves,
            state,
        }
    }

    fn trace(&self, enc: &mut CommandEncoder, atlas: &Texture) {
        let mut pass = enc.begin_compute_pass(&Default::default());
        pass.set_pipeline(&self.pipeline);
        pass.set_bind_group(0, &self.globals, &[]);
        pass.set_bind_group(1, &self.waves, &[]);
        pass.dispatch_workgroups(128, 1, 1);
        drop(pass);
        let mut output = atlas.as_image_copy();
        output.origin.y = RIM_Y;
        enc.copy_texture_to_texture(self.state.as_image_copy(), output, RIM_SIZE);
    }
}
impl RippleField {
    fn new(
        device: &Device,
        q: &Queue,
        inputs: &WaterInputs,
        shader: &ShaderModule,
        region: Region,
        rock: &crate::geology::Stone,
    ) -> Self {
        let transport = matches!(region, Region::Outflow);
        let (entry, [width, height], [x, y], shore) = match region {
            Region::Crown => ("surge", [POOL; 2], [0, LENGTH], Some(shoreline(rock))),
            Region::Feeder => ("whitecaps", [POOL; 2], [POOL, 0], None),
            Region::Splashes => ("rebound", [128, 2], [384, LENGTH + 64], None),
            Region::Riffles => ("riffles", RIFFLE_SIZE, [0, RIFFLE_Y], None),
            Region::Outflow => (
                "carryFoam",
                FROTH,
                [0, LENGTH + POOL],
                Some(foam_banks(rock)),
            ),
        };
        let desc = TextureDescriptor {
            label: Some("Shoreline"),
            size: Extent3d {
                width,
                height,
                depth_or_array_layers: 1,
            },
            mip_level_count: 1,
            sample_count: 1,
            dimension: TextureDimension::D2,
            format: Format::R8Unorm,
            usage: TextureUsages::TEXTURE_BINDING | TextureUsages::COPY_DST,
            view_formats: &[],
            texture_binding_view_dimension: None,
        };
        let mask = shore.map(|shore| {
            device
                .create_texture_with_data(q, &desc, util::TextureDataOrder::LayerMajor, &shore)
                .create_view(&Default::default())
        });
        let make = || {
            device.create_texture(&TextureDescriptor {
                label: Some("Local waves and advected foam"),
                format: HDR,
                usage: TextureUsages::STORAGE_BINDING
                    | TextureUsages::TEXTURE_BINDING
                    | TextureUsages::COPY_SRC,
                ..desc
            })
        };
        let state = [make(), make()];
        let departures = transport.then(|| [make(), make()]);
        let view = |t: &Texture| t.create_view(&Default::default());
        let waves = state.each_ref().map(view);
        let origins = departures.as_ref().map(|t| t.each_ref().map(view));
        let program = device.create_compute_pipeline(&ComputePipelineDescriptor {
            label: Some(entry),
            layout: None,
            module: shader,
            entry_point: Some(entry),
            compilation_options: Default::default(),
            cache: None,
        });
        let global = group(
            device,
            &program.get_bind_group_layout(0),
            &[inputs.uniform.as_entire_binding()],
        );
        let bind = |i: usize| {
            let mut entries = inputs.entries().to_vec();
            let order = [i, i ^ 1];
            for (binding, t) in order
                .map(|j| &waves[j])
                .into_iter()
                .chain(mask.iter())
                .chain(origins.iter().flat_map(|maps| order.map(|j| &maps[j])))
                .enumerate()
            {
                entries.push(BindGroupEntry {
                    binding: 11 + binding as u32,
                    resource: BindingResource::TextureView(t),
                });
            }
            device.create_bind_group(&BindGroupDescriptor {
                label: Some("Surface waves"),
                layout: &program.get_bind_group_layout(1),
                entries: &entries,
            })
        };
        let pair = [bind(0), bind(1)];
        Self {
            program,
            global,
            pair,
            state,
            departures,
            current: 0,
            offset: Origin3d { x, y, z: 0 },
        }
    }
    fn advance(&mut self, enc: &mut CommandEncoder, atlas: &Texture, steps: usize) {
        let size = self.state[0].size();
        {
            let mut pass = enc.begin_compute_pass(&Default::default());
            pass.set_pipeline(&self.program);
            pass.set_bind_group(0, &self.global, &[]);
            for _ in 0..steps {
                pass.set_bind_group(1, &self.pair[self.current], &[]);
                pass.dispatch_workgroups(size.width / 8, size.height.div_ceil(8), 1);
                self.current ^= 1;
            }
        }
        let mut output = atlas.as_image_copy();
        output.origin = self.offset;
        enc.copy_texture_to_texture(self.state[self.current].as_image_copy(), output, size);
        if let Some(fields) = &self.departures {
            let mut here = atlas.as_image_copy();
            here.origin.y = DEPARTURE_Y;
            enc.copy_texture_to_texture(fields[self.current].as_image_copy(), here, size);
        }
    }
}
