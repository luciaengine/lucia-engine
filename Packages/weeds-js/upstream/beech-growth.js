/*
 * Scaffold azimuth ordering and the beech reach curve adapted from
 * ProcThreeTree by SamG-Coder, src/shoot-layout.js and src/grow.js.
 *
 * MIT License
 *
 * Copyright (c) 2026 SamG-Coder and contributors
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */
import {stream} from './branching.js'

// Pre-plan the limbs separately from competition for light. Alternate
// between opposite sectors within each group of boughs, changing the
// phase and group size before the next group grows.
export function beechBoughs(seed,form){
  const random=stream(seed+2639),plans=[]
  const first=form.firstFork,last=Math.ceil(form.leader/form.step)
  const total=9
  while(plans.length<total){
    const count=Math.min(total-plans.length,4+Math.floor(2*random()))
    const phase=2*Math.PI*random()
    for(let i=0;i<count;i++){
      const rank=plans.length,slot=(i%2)*Math.ceil(count/2)+(i>>1)
      const u=(rank+random.range(.03,.94))/total
      const angle=phase+2*Math.PI*slot/count+random.range(-.36,.36)
      const reach=.58+.49*Math.sin(Math.PI*(u+.05))-.39*u
      const steps=reach*form.crown[0]*random.range(.69,1.05)/form.step
      const lift=form.scaffoldRise*random.range(.52,1.29)+.68*u
      const end=1.2*u*u-random.range(.22,.62)*(1-u)
      plans.push({at:Math.round(first+(last-first)*u),angle,lift,end,
        steps:Math.max(3,Math.round(steps)),sweep:random.range(-.59,.59)})
    }
  }
  return (dir,i)=>{
    const plan=plans[i]
    dir.set(Math.cos(plan.angle),plan.lift,Math.sin(plan.angle)).normalize()
    return plan
  }
}

// Heavy boughs leave the trunk uphill. Their outer wood sags below
// the arch while lighter side shoots still reach gaps in the canopy.
export function guideBough(dir,bough,t){
  const turn=bough.sweep/bough.steps
  const x=dir.x*Math.cos(turn)-dir.z*Math.sin(turn)
  dir.z=dir.x*Math.sin(turn)+dir.z*Math.cos(turn)
  dir.x=x
  const slope=bough.lift+(bough.end-bough.lift)*t**1.34
  dir.y=.16*dir.y+.84*Math.hypot(dir.x,dir.z)*slope
  return dir.normalize()
}
