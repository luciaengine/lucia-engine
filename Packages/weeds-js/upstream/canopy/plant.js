import {canopySteps} from './forest.js'
import {earlySteps} from './early.js'
import {heightAt} from './tree.js'
import {barkParts,pictureParts,farPart,farRows,treeName,buffersOf} from './prepare.js'

// Prepare every tree and the bark at once on a few workers, then plant.
function crew(make,size,lazy){
  const waiting=new Map(),idle=[],queue=[]
  let id=0,failed=null,spare=size,sending=false,closed=false
  // One task at a time: a message is copied on the spot, and the pictures of
  // whole trees take megabytes each.
  const next=()=>{
    if(sending||closed||failed||!queue.length)return
    if(!idle.length)return expand()
    const w=idle.pop(),task=queue.shift();w.task=task
    // The rendered strips are consumed once. Transfer them to the joining
    // worker instead of copying up to 33 MB on the main thread. A worker
    // whose script might still fail to load needs its retry data intact.
    // A far job also needs the live wood and a small shoot sheet. Those
    // buffers have to be copied. Never post a pool's worth in one turn.
    if(task.job==='far'){
      sending=true
      setTimeout(()=>{sending=false;next()})
    }
    try{w.postMessage(task,task.parts&&w.works?buffersOf(task.parts):[])}
    catch(error){
      waiting.get(task.id).fail(error);waiting.delete(task.id)
      w.task=null;idle.push(w)
    }
    if(!sending&&idle.length&&queue.length)setTimeout(next)
  }
  const workers=[]
  const hire=()=>{
    const w=make()
    w.onmessage=({data})=>{
      if(closed)return
      w.works=true;w.task=null
      const {done,fail,parts}=waiting.get(data.id)
      if(data.error)fail(new Error(data.error))
      else if(data.more){
        // The rest follows piece by piece, and the worker is busy until then.
        const parts=Array.from({length:data.more},()=>{const part={};part.promise=new Promise((done,fail)=>Object.assign(part,{done,fail}));part.promise.catch(()=>{});return part})
        data.result.later=parts.map(p=>p.promise)
        waiting.set(data.id,{parts,fail:e=>parts.forEach(p=>p.fail(e))})
        return done(data.result)
      }else if(parts){
        parts.shift().done(data.late)
        if(parts.length)return
      }else done(data.result)
      waiting.delete(data.id)
      idle.push(w);next()
    }
    w.onerror=e=>{
      if(closed)return
      // A script that did not load, say on a busy line, gets another try.
      if(!w.works&&spare>0){
        spare--;w.terminate();workers.splice(workers.indexOf(w),1)
        const free=idle.indexOf(w)
        if(free>=0)idle.splice(free,1)
        if(w.task)queue.unshift(w.task)
        hire();return next()
      }
      failed=new Error(e.message||'A tree worker did not start');for(const {fail} of waiting.values())fail(failed)
    }
    idle.push(w);workers.push(w)
  }
  // A prepared batch may need no workers. The bundled demo creates each
  // worker from an inline module, so spread that work across separate tasks.
  let pending=false
  function expand(){
    if(!lazy||pending||workers.length>=size)return
    pending=true
    setTimeout(()=>{
      pending=false
      if(closed||failed||!queue.length)return
      try{
        if(!idle.length)hire()
        next()
        if(queue.length)expand()
      }catch(error){
        failed=error
        for(const {fail} of waiting.values())fail(error)
      }
    })
  }
  if(!lazy)for(let i=0;i<size;i++)hire()
  const run=task=>{
    const result=new Promise((done,fail)=>{if(failed)return fail(failed);waiting.set(++id,{done,fail});queue.push({...task,id});next()})
    // The caller waits for several of them and hears of the first failure.
    result.catch(()=>{})
    return result
  }
  return {run,
    close(){
      if(closed)return
      closed=true
      idle.length=queue.length=0
      for(const w of workers)w.terminate()
      // A discarded scene must not leave .complete waiting for a worker
      // that can no longer reply.
      failed??=new Error('Tree workers stopped')
      for(const {fail} of waiting.values())fail(failed)
      waiting.clear()
    }}
}

// Shown in the performance panel of the browser.
const mark=name=>globalThis.performance?.mark?.('trees '+name)
async function inSteps(steps){
  let step=steps.next()
  for(;!step.done;step=steps.next())await (globalThis.scheduler?.yield?.()??new Promise(r=>setTimeout(r)))
  return step.value
}

/**
 * Plant trees on a list of places without holding up the page.
 * places: {at:[x,y,z], seed=1, kind='oak', age=1, turn, scale, tall, tone, warm}. Places of
 * the same kind, seed and age share one tree, so a handful of seeds plants a wood.
 * far: false, or the species that get pictures of whole trees for the distance.
 * prepared(name) may hand in the result of a job, or a promise of it, instead of
 * having it done here. See bakeTrees.
 * stage:{renderer,scene,camera} builds the shaders while the trees grow, adds the
 * trees to the scene and gets them onto the graphics card before it returns.
 * `complete` resolves once the pictures for the far distance are in as well.
 */
export function plantTrees(places,options){
  return plantBatch(places,options)
}

// The lab keeps the finished jobs for the second ring of the same wood.
// Cache only within that planting. No global worker or asset cache survives it.
export async function plantBatch(places,{height=18,threads,worker,prepared,stage,...options}={},keep=null){
  const make=worker??(()=>new Worker(new URL('./worker.js',import.meta.url),{type:'module'}))
  const seen=new Map(),list=[]
  const rows=places.map(({seed=1,kind='oak',age=1,habit,...p})=>{
    const key=[kind,seed,age,JSON.stringify(habit??0)].join(' ')
    if(!seen.has(key)){seen.set(key,list.length);list.push({kind,seed,age,habit})}
    return {turn:(p.at[0]*12.9898+p.at[2]*78.233)%6.2832,...p,tree:seen.get(key)}
  })
  const kinds=[...new Set(list.map(t=>t.kind))],jobs=list.length+(1+pictureParts.length+barkParts.length)*kinds.length
  const pictured=kind=>options.far!==false&&(!Array.isArray(options.far)||options.far.includes(kind))
  const size=Math.max(1,Math.min(jobs,threads??Math.max(1,Math.min(8,(navigator.hardwareConcurrency??4)-1))))
  const team=crew(make,size,!worker)
  // Each tree needs limbs up to the height a body reaches in the smallest copy.
  const limbsOf=options.contacts?list.map((_,i)=>{
    const scale=Math.min(...rows.filter(r=>r.tree===i).map(r=>(r.scale??1)*Math.min(1,r.tall??1)))
    return {reach:(options.limbs?.reach??2.6)/scale,solid:(options.limbs?.solid??.05)/scale}
  }):null
  const ready=async(name,task)=>{
    let result=await prepared?.(name)
    // A tree from a file without limbs stays stiff. Grow it again instead.
    if(!result||limbsOf&&result.packets&&!result.limbs)result=await task()
    keep?.set(name,result)
    return result
  }
  const far=kinds.some(pictured)?'later':false
  const first=stage?.onPreview&&list.length===1
  let preview=null,extra=null
  const warm=(stand,built,phase)=>stand.warm(stage.renderer,stage.scene,stage.camera,undefined,built,phase,stage.drawFrame)
  const rehearse=async(stand,phase)=>{
    stage.scene.add(stand.group)
    try{await warm(stand,false,phase)}
    finally{stand.group.removeFromParent()}
  }
  const early=stage&&(async()=>{
    const stand=await inSteps(earlySteps(list,{...options,far}))
    try{await rehearse(stand,first?'primary':null)}
    catch(e){stand.dispose();throw e}
    mark('shaders')
    return stand
  })()
  early?.catch(()=>{})
  try{
    const small=first&&team.run({job:'preview',kind:list[0].kind})
    // The trees take longest, so they go first.
    const grown=Promise.all(list.map(({kind,seed,age,habit},i)=>ready(treeName('tree',kind,seed,height,habit,age),()=>team.run({job:'tree',kind,options:{seed,height:heightAt(age,height),age,habit,limbs:limbsOf?.[i]}}))))
    grown.catch(()=>{})
    const cork=ready('cork',()=>team.run({job:'cork'})),bark={}
    const drawn=Object.fromEntries(kinds.map(kind=>[kind,ready('pictures '+kind,async()=>team.run({job:'joinPictures',parts:await Promise.all(pictureParts.map(rows=>team.run({job:'picture',kind,rows})))}))]))
    const barks=kinds.map(async kind=>{bark[kind]={bark:await ready('bark '+kind,async()=>team.run({job:'joinBark',parts:await Promise.all(barkParts.map(rows=>team.run({job:'bark',kind,rows})))})),cork:await cork,pictures:await drawn[kind]}})
    for(const p of [cork,...Object.values(drawn),...barks])Promise.resolve(p).catch(()=>{})
    const trees=(await grown).map(t=>({...t,wood:t.wood.slice()}))
    mark('grown')
    if(first){
      const charts=await small
      preview=await inSteps(canopySteps(trees,rows,{...options,far:false,bark:{[list[0].kind]:charts}}))
      const stand=await early
      stage.scene.add(preview.group)
      await warm(preview,true,'primary')
      stage.onPreview(preview)
      mark('preview')
      // Build the remaining programs from the tiny stand-ins while the
      // full charts are being painted. Do not bind a full sheet by accident
      // in compileAsync before the upload queue has a chance to split it.
      extra=new Promise(requestAnimationFrame).then(()=>rehearse(stand,'detail'))
      extra.catch(()=>{})
    }
    // A tree from a file may come without its two finest levels of wood. Those
    // are grown here, behind the scenes.
    trees.forEach((t,i)=>{
      if(t.wood[0]||t.later)return
      const {kind,seed,age,habit}=list[i],full=team.run({job:'tree',kind,options:{seed,height:heightAt(age,height),age,habit,limbs:limbsOf?.[i]}})
      t.later=[0,1].map(async k=>(await full).later[k]);for(const p of t.later)p.catch(()=>{})
    })
    await Promise.all(barks)
    mark('painted')
    const canopy=await inSteps(canopySteps(trees,rows,{...options,bark,far}))
    if(stage){
      const stand=await early
      await extra
      stage.scene.add(canopy.group)
      try{await warm(canopy,true)}
      catch(e){canopy.dispose();throw e}
      preview?.dispose()
      stand.dispose()
    }
    mark('planted')
    let gone=false
    const dispose=canopy.dispose
    canopy.dispose=()=>{gone=true;team.close();dispose()}
    // The trees can stand already. The finest wood and the far pictures follow
    // one by one, until then the next level takes their place.
    const pause=()=>new Promise(r=>requestAnimationFrame(r))
    canopy.complete=(async()=>{
      let line=Promise.resolve()
      const inTurn=f=>line=line.then(()=>gone||f()).then(pause)
      try{
        const fine=Promise.all(trees.map(async(t,i)=>{
          if(t.later)for(const [k,late] of t.later.entries()){
            const w=await late
            await inTurn(()=>canopy.setWood(i,w,t.later.length-1-k))
          }
        }))
        if(!kinds.some(pictured))return void await fine
        fine.catch(()=>{})
        const sheets=Object.fromEntries(await Promise.all(kinds.map(async k=>[k,(await drawn[k]).sheet])))
        // Split a lone model across the pool. Once there is a model for
        // every worker, send each set of source buffers just once.
        const whole=list.filter(t=>pictured(t.kind)).length>=size
        const jobs=list.map(({kind,seed,age,habit},i)=>pictured(kind)?ready(treeName('far',kind,seed,height,habit,age),async()=>{
          const task={job:'far',tree:farPart(trees[i]),sheet:sheets[kind]}
          if(whole)return team.run(task)
          const parts=await Promise.all(farRows.map(rows=>team.run({...task,rows})))
          return team.run({job:'joinFar',parts})
        }):null)
        for(const job of jobs)job?.catch(()=>{})
        for(let i=0;i<jobs.length;i++){const far=await jobs[i];if(gone)return;if(far)await inTurn(()=>canopy.setFar(i,far))}
        await fine
      }catch(error){
        if(!gone)throw error
      }finally{team.close()}
    })()
    canopy.complete.catch(()=>{})
    return canopy
  }catch(error){
    team.close();preview?.dispose()
    await extra?.catch(()=>{})
    early?.then(stand=>stand.dispose(),()=>{})
    throw error
  }
}
