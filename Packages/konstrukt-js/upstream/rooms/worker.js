// Module worker for loadRoomPanels(). One message with { lamp } or { year }, one answer with the bytes.
import { paintPanels } from './panels.js'

self.onmessage = ({ data }) => {
  const bytes = paintPanels(data)
  self.postMessage(bytes, [bytes.buffer])
}
