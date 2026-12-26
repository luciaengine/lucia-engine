//! What snow promises: colours that were measured, steady with distance, valid in every state.
use matsynth::rng::Rng;
use matsynth::snow::{At, glint, look, optics};

fn mean(a: At) -> [f64; 3] {
    let mut r = Rng::new(9);
    let mut sum = [0.0; 3];
    for _ in 0..4000 {
        let l = look(&At { p: [r.range(0.0, 9.0), 0.0, r.range(0.0, 9.0)], ..a });
        (0..3).for_each(|k| sum[k] += f64::from(l.albedo[k]) / 4000.0);
    }
    sum
}

#[test]
fn every_state_is_a_real_surface() {
    let mut r = Rng::new(2);
    for i in 0..20_000 {
        let n = if i % 3 == 0 { [0.0, 0.0, 1.0] } else { [0.0, 1.0, 0.0] };
        let a = At { p: [r.range(-40.0, 40.0), r.range(-1.0, 1.0), r.range(-40.0, 40.0)], n, px: r.range(0.0002, 0.03), rho: r.range(30.0, 917.0), grain: r.range(0.00005, 0.0015), broken: r.f(), groomed: r.f(), wind: r.f(), turn: r.range(-4.0, 4.0), wet: r.f(), thick: r.range(0.0, 0.5), under: [0.1; 3] };
        let l = look(&a);
        let len: f32 = l.normal.iter().map(|n| n * n).sum();
        let ok = l.albedo.iter().all(|c| (0.003..=0.985).contains(c)) && (0.03..=1.0).contains(&l.rough) && (len - 1.0).abs() < 1e-3 && l.height.abs() < 0.06 && l.reach.iter().all(|r| *r > 0.0 && r.is_finite());
        assert!(ok, "{a:?}: {l:?}");
    }
}

/// Clean snow gives back 0.96 to 0.99 of visible light, old and wet or not (Warren 1982, Grenfell 1994).
/// Ice with few bubbles gives back less, and far more of the blue than of the red.
#[test]
fn colours_are_the_measured_ones() {
    for (name, a) in [("powder", At::powder()), ("groomed", At::groomed()), ("windpack", At::windpack())] {
        let (deep, reach, _) = optics(a.rho, a.grain);
        println!("{name:9} {deep:.3?} reach {reach:.2?} m");
        assert!(deep.iter().all(|c| (0.95..1.0).contains(c)), "{name} {deep:?}");
        assert!(reach[2] > 3.0 * reach[0], "blue goes deepest");
    }
    let (old, _, _) = optics(500.0, 0.001);
    let (ice, _, _) = optics(912.0, 0.0003);
    println!("old       {old:.3?}\nice       {ice:.3?}");
    assert!((0.88..0.95).contains(&old[0]) && old[2] > 0.98);
    assert!((0.35..0.70).contains(&ice[0]) && ice[2] > 0.85);
}

#[test]
fn colour_holds_from_near_to_far() {
    for (name, a) in [("powder", At::powder()), ("groomed", At::groomed()), ("wind", At::windpack()), ("lumps", At { broken: 1.0, ..At::powder() }), ("slush", At::slush()), ("ice", At::ice())] {
        let (near, far) = (mean(At { px: 0.0003, ..a }), mean(At { px: 0.05, ..a }));
        let off = (0..3).map(|k| (far[k] / near[k] - 1.0).abs()).fold(0.0, f64::max);
        println!("{name:8} {off:.3} {near:.3?}");
        assert!(off < 0.05, "{name} drifts by {off}");
    }
}

#[test]
fn a_thin_layer_lets_the_ground_through() {
    let red = |thick: f32| mean(At { thick, ..At::powder() })[0];
    let (dust, some, much) = (red(0.004), red(0.03), red(0.5));
    println!("{dust:.2} {some:.2} {much:.2}");
    assert!(dust < 0.6 && some > dust + 0.1 && much > 0.95);
}

/// As much light on the whole, whether a pixel sees one crystal or thousands.
#[test]
fn sparks_send_the_same_light_from_near_and_far() {
    let mut r = Rng::new(4);
    let half = [0.36, 0.8, 0.48];
    let mut light = |px: f32| {
        let n = 2_000_000;
        (0..n).map(|_| f64::from(glint([r.range(-50.0, 50.0), r.range(-0.2, 0.2), r.range(-50.0, 50.0)], half, px, 1.0))).sum::<f64>() / f64::from(n)
    };
    let (near, mid, far) = (light(0.0005), light(0.004), light(0.05));
    println!("{near:.4} {mid:.4} {far:.4}");
    assert!((mid / near - 1.0).abs() < 0.25 && (far / near - 1.0).abs() < 0.25);
}
