import { MeshStandardMaterial } from 'three'
import { NOISE } from './textures.js'

// Shared elevations keep headers and face stones in bond around the corners.
export const beds = [-4, -3.32, -2.6, -2, -1.32, -.74, -.12, .37, .98, 1.65, 2.24, 2.72, 3.43, 4.12, 4.57, 5.2, 5.65, 6]

// Project along the face in metres, independent of the mitres. Each bed
// has its own block length, joint phase and repair colour.
export function revetmentMaterial() {
  const material = new MeshStandardMaterial({ roughness: .88 })
  material.color.setRGB(.34, .27, .19) // replaced by the WebGL shader
  material.onBeforeCompile = shader => {
    shader.vertexShader = shader.vertexShader.replace('#include <common>', `
      #include <common>
      attribute vec2 wear;
      varying vec4 course;`).replace('#include <begin_vertex>', `
      #include <begin_vertex>
      course=vec4(uv,wear);`)
    shader.fragmentShader = shader.fragmentShader.replace('#include <common>', `
      #include <common>
      ${NOISE}
      varying vec4 course;`).replace('#include <color_fragment>', `
      vec2 p=vec2(course.x,6.-course.w);
      float bed=floor(course.y), size=.72+.32*h21(vec2(bed,7.));
      float u=p.x/size+h21(vec2(8.,bed));
      float boundary=floor(u+.5);
      float dx=u-boundary-.45*(h21(vec2(boundary,bed))-.5);
      vec2 id=vec2(boundary-step(dx,0.),bed);
      float r=h21(id+31.), mineral=fb(p*3.+r*13.), grain=vn(p*39.);
      float repair=fb(id*.155+13.);
      float dy=fract(course.y+.5)-.5;
      float chip=.026*(mineral-.55)+.014*(grain-.5);
      float gap=min(abs(dx)*size,abs(dy)*.58)+chip;
      float aa=max(.002,.5*fwidth(p.x)+.25*fwidth(p.y));
      float joint=1.-smoothstep(.009-aa,.009+aa,gap);
      float lip=1.-smoothstep(.026-aa,.045+aa,gap);
      vec3 stone=mix(vec3(.236,.183,.137),vec3(.55,.416,.28),r);
      stone=mix(stone,vec3(.29,.266,.24),smoothstep(.53,.69,repair)*.74);
      stone*=.49+.59*mineral+.36*grain;
      stone*=.77+.39*fb(p*.42+17.);
      float bevel=abs(dx)*size<abs(dy)*.58 ? .25*sign(dx) : -.42*sign(dy);
      stone*=1.+bevel*lip*(1.-joint)-.43*joint;
      float trail=fb(p*vec2(1.43,.17)+7.);
      float waterline=course.z-.19*trail-.047*mineral;
      float damp=1.-smoothstep(.02,.42,waterline);
      stone*=1.-.33*exp(-max(course.z,0.)*.83)-.4*smoothstep(.51,.81,trail);
      stone=mix(stone,stone*vec3(.29,.42,.33),damp);
      stone*=1.-.38*exp(-max(0.,5.72-p.y)*1.6)*trail;
      diffuseColor.rgb=stone;`)
  }
  return material
}

const mix = (a, b, t) => [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t]

export function revetment(s, m, A, B, C, D, foot, full) {
  const [nx, , nz] = m.normal(), [tx, , tz] = m.tangent()
  const at = (a, b, y, proud) => {
    const [x, z] = mix(a, b, (y + 4) / 10)
    return [x + nx * proud, y, z + nz * proud]
  }
  const course = (low, high, p, q, i = 0, j = beds.length - 1) => {
    const P = [at(A, D, low, p), at(B, C, low, p), at(B, C, high, q), at(A, D, high, q)]
    s.quad('scarp', P, P.map(([x, , z], k) => [x * tx + z * tz, k < 2 ? i : j]), P.map(([, y]) => [y - foot, 6 - y]), [m.normal()])
  }
  if (!full) return course(-4, 6, 0, 0)
  for (let i = 0; i < beds.length - 1; i++) {
    const y = beds[i], top = beds[i + 1], t = .024 / (top - y)
    course(y, y + .024, 0, .018, i, i + t)
    course(y + .024, top - .024, .018, .018, i + t, i + 1 - t)
    course(top - .024, top, .018, 0, i + 1 - t, i + 1)
  }
}
