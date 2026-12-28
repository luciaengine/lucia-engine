use super::*;

// The roof closes over the feeder in less than three metres. The other
// reach steps up through a boulder field. Probe each at water level,
// spacing the origins uniformly along that channel's longitudinal axis.
pub(super) const REACH: [V; 12] = [
    V::new(-1.793, 4.658, -24.912),
    V::new(-1.838, 4.813, -25.763),
    V::new(-1.710, 4.936, -26.614),
    V::new(-1.765, 5.011, -27.465),
    V::new(-0.233, 0.079, 10.926),
    V::new(-0.059, 0.431, 13.094),
    V::new(0.13, 0.773, 15.262),
    V::new(0.135, 1.163, 17.43),
    // Inside the falling jet. Each point follows the mean ballistic
    // path, from the rebounding spray up to the falling edge.
    V::new(-1.593, 0.165, -23.64),
    V::new(-1.648, 1.567, -23.89),
    V::new(-1.730, 2.969, -24.21),
    V::new(-1.848, 4.371, -24.76),
];
pub(super) const OFFSET: u32 = 512;
const FACE: u32 = 128;
const ROWS: u32 = 6;
pub(super) const HEIGHT: u32 = FACE * ROWS;
pub(super) const WIDTH: u32 = 12 * FACE;

impl Renderer {
    /// Capture the nearest incoming light and its range once, after
    /// the shadow and diffuse irradiance passes. Keep a texel of guard
    /// on each edge for bilinear samples across a cube face boundary.
    pub(super) fn capture_channel(&self, enc: &mut CommandEncoder, base: Globals) {
        let size = Extent3d {
            width: WIDTH,
            height: HEIGHT,
            depth_or_array_layers: 1,
        };
        let cube = self.d.create_texture(&TextureDescriptor {
            label: Some("Light along both channels"),
            size,
            mip_level_count: 1,
            sample_count: 1,
            dimension: TextureDimension::D2,
            format: HDR,
            usage: TextureUsages::RENDER_ATTACHMENT | TextureUsages::COPY_SRC,
            view_formats: &[],
            texture_binding_view_dimension: None,
        });
        let color = cube.create_view(&Default::default());
        let depth = target(&self.d, WIDTH, size.height, DEPTH);
        let layout = self.program.mirror_ground.get_bind_group_layout(0);
        let w = FACE as f32;
        let half_angle = (w / (w - 2.)).atan();
        let proj = glam::camera::rh::proj::directx::perspective(2. * half_angle, 1., 0.015, 60.);
        let mut pass = begin(enc, Some(&color), Some(&depth));
        pass.set_bind_group(1, &self.samples, &[]);
        for (row, eye) in REACH.into_iter().enumerate() {
            let axes = [V::X, -V::X, V::Y, -V::Y, V::Z, -V::Z];
            for (col, dir) in axes.into_iter().enumerate() {
                let up = if dir.y == 0. { V::Y } else { V::Z };
                let vp = proj * glam::camera::rh::view::look_to_mat4(eye, dir, up);
                let mut view = base;
                view.vp = vp.to_cols_array();
                view.inv = vp.inverse().to_cols_array();
                view.eye = eye.extend(0.).to_array();
                view.light[3] = 8.;
                view.res = [w, w, 0., 0.];
                let buffer = self.d.create_buffer_init(&util::BufferInitDescriptor {
                    label: Some("Radiance face"),
                    contents: bytemuck::bytes_of(&view),
                    usage: BufferUsages::UNIFORM,
                });
                let group = self.wind.bind(&self.d, &layout, &buffer);
                let column = col as u32 + 6 * (row as u32 / ROWS);
                let (x, y) = (FACE * column, FACE * (row as u32 % ROWS));
                pass.set_viewport(x as f32, y as f32, w, w, 0., 1.);
                pass.set_scissor_rect(x, y, FACE, FACE);
                pass.set_bind_group(0, &group, &[]);
                pass.set_pipeline(&self.program.mirror_ground);
                for layer in &self.ground {
                    layer.draw(&mut pass, vp, View::Mirror(1.));
                }
                pass.set_pipeline(&self.program.mirror_leaves);
                for layer in &self.leaves {
                    layer.draw(&mut pass, vp, View::Mirror(1.));
                }
                pass.set_pipeline(&self.program.sky);
                pass.draw(0..3, 0..1);
            }
        }
        drop(pass);
        let mut output = self.plunge.atlas.as_image_copy();
        output.origin.x = OFFSET;
        enc.copy_texture_to_texture(cube.as_image_copy(), output, size);
    }
}
