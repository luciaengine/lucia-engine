// A long build is a generator that pauses between short pieces of work. The
// public calls run it to the end. A host can spread the same build over frames.
export function complete(stages) {
  let step
  do step = stages.next(); while (!step.done)
  return step.value
}
