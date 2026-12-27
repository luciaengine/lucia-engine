pub mod camera;
mod contacts;
mod cushion;
pub mod drift;
mod flora;
pub mod geology;
pub mod hydraulics;
mod joints;
mod lens;
pub mod lighting;
pub mod math;
pub mod mesh;
mod relief;
mod seepage;
mod shelf;
mod shelter;
mod spalls;
mod support;

#[cfg(test)]
mod tests;

pub const LEAF_BATCHES: usize = 4;
pub async fn generate(
    stone: &geology::Stone,
    progress: impl AsyncFn(u8, &'static str),
) -> (
    [mesh::Mesh; 2],
    [mesh::Mesh; LEAF_BATCHES],
    deposits::Alluvium,
) {
    let mut ground = mesh::Mesh::sized(10_971_000, 500_000);
    let mut leaves = mesh::Mesh::sized(10_936_000, 13_220_000);
    stone.mesh(&mut ground);
    let count = ground.verts.len();
    progress(8, "Carving the cliffs").await;
    stone.refine(&mut ground);
    progress(15, "Fracturing the rock").await;
    ground.idx.reserve_exact(3 * 20_610_000 - ground.idx.len());
    spalls::fracture(stone, &mut ground);
    let rock_triangles = ground.idx.len() / 3;
    progress(20, "Tracing the streams").await;
    let support = support::Support::new(&ground);
    seepage::drain(stone, &support, &mut ground);
    let soil = geology::soil(&mut ground);
    progress(24, "Growing the canopy").await;
    let mut forest = flora::Grove::new(stone, &mut ground, &mut leaves, soil, &support);
    forest.canopy();
    forest.colonize(count);
    let mut cover = deposits::Alluvium::default();
    forest.detail(&mut cover);
    forest.outcrops(count);
    forest.spray_garden(count);
    // Keep the canopy, cliff vegetation and streambed in independent
    // batches below the 256 MiB guaranteed WebGPU buffer size.
    let crown = std::mem::replace(forest.leaves, mesh::Mesh::sized(10_770_000, 14_170_000));
    progress(34, "Planting the banks").await;
    forest.cliff_garden();
    forest.ledges(rock_triangles);
    forest.pockets(rock_triangles);
    forest.rain_roots();
    forest.crevices(rock_triangles);
    progress(41, "Growing the understory").await;
    forest.cushions(rock_triangles);
    forest.periphyton(rock_triangles);
    forest.understory();
    forest.rain_fringe();
    forest.talus_colony();
    let mut banks = std::mem::replace(forest.leaves, mesh::Mesh::sized(10_826_000, 14_260_000));
    progress(48, "Shaping the riverbed").await;
    forest.water_moss(rock_triangles);
    forest.shelf_plants(rock_triangles);
    let start = forest.wood.idx.len();
    let mut cover = deposits::sediment(stone, forest.wood, soil, &support, cover);
    let mut gravel = deposits::Gravel::from_mesh(forest.wood, start);
    forest.grass_beds(&gravel, &mut cover);
    forest.streambed(&mut gravel, &mut cover);
    drop(gravel);
    let water = std::mem::replace(forest.leaves, mesh::Mesh::sized(3_741_000, 4_862_000));
    progress(56, "Growing the forest").await;
    forest.flush();
    forest.timber.wounds(stone);
    forest.timber.colliders(&mut forest.wood.stems);
    let timber = forest.timber.surface();
    forest.tree_garden(&timber, &mut banks.shoots);
    let mut layers = [crown, banks, water, leaves];
    progress(71, "Shading the forest").await;
    deposits::occlude(stone, &mut ground, &mut layers);
    ([ground, timber], layers, cover)
}

pub mod render;

pub mod deposits;
pub mod water;

#[cfg(not(target_arch = "wasm32"))]
pub fn block_on<F: std::future::Future>(future: F) -> F::Output {
    use std::task::{Context, Poll, RawWaker, RawWakerVTable, Waker};
    fn clone_waker(data: *const ()) -> RawWaker {
        RawWaker::new(data, &VTABLE)
    }
    fn noop(_: *const ()) {}
    static VTABLE: RawWakerVTable = RawWakerVTable::new(clone_waker, noop, noop, noop);
    let waker = unsafe { Waker::from_raw(RawWaker::new(std::ptr::null(), &VTABLE)) };
    let mut cx = Context::from_waker(&waker);
    let mut pinned = std::pin::pin!(future);
    loop {
        match pinned.as_mut().poll(&mut cx) {
            Poll::Ready(value) => return value,
            Poll::Pending => std::thread::yield_now(),
        }
    }
}

#[cfg(not(target_arch = "wasm32"))]
pub fn generate_sync(
    stone: &geology::Stone,
    on_progress: &mut dyn FnMut(u8, &'static str),
) -> (
    [mesh::Mesh; 2],
    [mesh::Mesh; LEAF_BATCHES],
    deposits::Alluvium,
) {
    let progress = std::cell::RefCell::new(on_progress);
    block_on(generate(stone, async |percent, stage| {
        progress.borrow_mut()(percent, stage);
    }))
}
#[cfg(target_arch = "wasm32")]
mod browser {
    use super::{camera::Camera, geology, math::*, render::Renderer};
    use wasm_bindgen::prelude::*;
    use wasm_bindgen_futures::{JsFuture, js_sys};
    use web_sys::HtmlCanvasElement;
    #[wasm_bindgen]
    pub struct Ravine {
        stone: geology::Stone,
        drift: crate::drift::Drift,
        camera: Camera,
        gfx: Renderer,
    }

    #[wasm_bindgen]
    impl Ravine {
        pub async fn create(
            canvas: HtmlCanvasElement,
            on_progress: Option<js_sys::Function>,
        ) -> Result<Ravine, JsValue> {
            console_error_panic_hook::set_once();
            // Yield between batches so the menu can paint during CPU generation.
            let progress = async |percent: u8, stage: &'static str| {
                let Some(on_progress) = &on_progress else {
                    return;
                };
                let paint = on_progress
                    .call2(&JsValue::UNDEFINED, &percent.into(), &stage.into())
                    .unwrap_throw();
                JsFuture::from(js_sys::Promise::resolve(&paint))
                    .await
                    .unwrap_throw();
            };
            progress(5, "Shaping the ravine").await;
            let stone = geology::Stone::new();
            let (mut ground, leaves, cover) = crate::generate(&stone, &progress).await;
            progress(73, "Tracing the light").await;
            let camera = Camera::in_gorge(&mut ground[0]);
            let field = crate::lighting::voxelize(&stone, ground.each_ref(), &leaves);
            let channel = crate::hydraulics::bathymetry(&stone);
            progress(76, "Preparing the water").await;
            let gfx = Renderer::new(
                canvas,
                ground,
                leaves,
                bytemuck::cast_slice(&field),
                &cover.0,
                bytemuck::cast_slice(&channel),
                &stone,
                progress,
            )
            .await?;
            let drift = crate::drift::Drift::new(&stone);
            Ok(Self {
                stone,
                camera,
                gfx,
                drift,
            })
        }
        pub fn frame(&mut self, dt: f32, x: f32, y: f32, z: f32, dx: f32, dy: f32) -> u32 {
            self.camera.look(dx, dy);
            self.camera.update(&self.stone, dt, v(x, y, z));
            self.gfx
                .draw(&self.camera, dt, &mut self.drift, &self.stone)
        }
        pub fn latency_ms(&self) -> f32 {
            self.gfx.latency_ms()
        }
        pub fn frame_pending(&self) -> bool {
            self.gfx.frame_pending()
        }
        // Only compiled in visual regression builds. No camera shortcuts or
        // test data enter the release module.
        #[cfg(feature = "probes")]
        pub fn pose(&mut self, p: &[f32]) {
            self.camera.reset_medium();
            self.camera.eye = v(p[0], p[1], p[2]);
            self.camera.yaw = p[3];
            self.camera.pitch = p[4];
            self.camera.velocity = V::ZERO;
            self.camera.splash = 99.;
            self.camera.wake = V::splat(99.);
            self.gfx.cut(p[5]);
        }
        #[cfg(feature = "probes")]
        pub fn coordinates(&self) -> Vec<f32> {
            let c = &self.camera;
            vec![
                c.eye.x,
                c.eye.y,
                c.eye.z,
                c.yaw,
                c.pitch,
                self.stone.dist(c.eye),
            ]
        }
        pub fn resize(&mut self, w: u32, h: u32, scale: f32) {
            self.gfx.resize(w, h, scale)
        }
    }
}
