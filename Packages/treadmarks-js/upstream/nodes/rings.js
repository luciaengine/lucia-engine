import { Fn, If, dot, positionLocal, smoothstep, uniform, vec2 } from 'three/tsl'

// Contact only. The host owns the water colour and reflection. Pulse
// centres follow the floating origin of the relief geometry.
export function ringSlope(rings, depth) {
  return rings ? Fn(() => {
    const result = vec2(0).toVar()
    If(depth.greaterThan(0), () => {
      const channel = smoothstep(.001, .023, depth)
      for (const pulse of rings.waves) {
        const wake = uniform(pulse)
        const d = positionLocal.xz.sub(wake.xy)
        const r = dot(d, d).add(.000001).sqrt()
        const life = wake.w.lessThan(0).select(rings.impactDuration, rings.duration)
        const tail = smoothstep(0, .019, wake.z).mul(smoothstep(.068, life, wake.z).oneMinus())
        const front = r.sub(wake.z.mul(channel.mul(.074).add(.452)))
        const crest = smoothstep(.005, .102, front.abs()).oneMinus()
        const envelope = tail.mul(wake.w.abs()).mul(channel.mul(.032).add(.016)).mul(crest)
        result.addAssign(d.div(r).mul(envelope).mul(front.mul(178).cos()))
      }
    })
    return result
  })() : vec2(0)
}
