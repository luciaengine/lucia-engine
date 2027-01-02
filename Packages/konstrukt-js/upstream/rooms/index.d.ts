/** candle: one in a dish. candlestick: three arms. oil: glass chimney. electric: shade, pendant or drum. */
export type RoomLamp = 'candle' | 'candlestick' | 'oil' | 'electric'
export interface RoomPeriod {
  lamp?: RoomLamp
  /** Picks the lamp: before 1550 a candle, before 1790 a candlestick, before 1890 an oil lamp. `lamp` wins. */
  year?: number
}
/** Paints all room panels, about a second of work. Safe in a worker, needs neither Three nor the DOM. */
export function paintRoomPanels(options?: RoomPeriod): Uint8Array<ArrayBuffer>
/** Paints them in the worker that `createWorker` returns, or on the page when there is none. */
export function loadRoomPanels(options?: RoomPeriod & { createWorker?: () => Worker }): Promise<Uint8Array<ArrayBuffer>>
