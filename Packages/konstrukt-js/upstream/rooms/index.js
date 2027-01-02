// Paint the furnished panels away from the page. Imports neither Three nor TSL.
import { lampStyle, paintPanels } from './panels.js'

/** About a second of work. Transfer `bytes.buffer` when it leaves a worker. */
export const paintRoomPanels = options => paintPanels(options)

/**
 * The same bytes, painted by a worker that runs konstruktjs/rooms/worker.
 * `createWorker` returns it, so the bundler of the host sees the URL. Without
 * it, or when the worker cannot start, the page paints them itself.
 */
export async function loadRoomPanels({ createWorker, lamp, year } = {}) {
  const light = lampStyle({ lamp, year })
  let worker
  try {
    worker = createWorker?.()
    if (worker) return await new Promise((done, fail) => {
      worker.onmessage = ({ data }) => data instanceof Uint8Array ? done(data) : fail(new Error('The room worker sent no panels.'))
      worker.onerror = worker.onmessageerror = e => { e.preventDefault?.(); fail(new Error(e.message || 'The room worker did not start.')) }
      worker.postMessage({ lamp: light })
    })
  } catch (e) {
    console.warn('KonstruktJS paints the rooms on the page. ' + e.message)
  } finally {
    worker?.terminate()
  }
  return paintPanels({ lamp: light })
}
