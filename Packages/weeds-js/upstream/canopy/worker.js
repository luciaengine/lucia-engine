import {jobs,buffersOf} from './prepare.js'
self.onmessage=({data:{id,job,...task}})=>{
  try{
    // Some of the work may follow once the result is out.
    const rest=[]
    const result=jobs[job](task,f=>rest.push(f))
    self.postMessage({id,result,more:rest.length},buffersOf(result))
    for(const f of rest){const late=f();self.postMessage({id,late},buffersOf(late))}
  }catch(error){self.postMessage({id,error:String(error?.message??error)})}
}
