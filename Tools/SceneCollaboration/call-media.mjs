// A call publishes one audio track and at most one video source. The browser
// asks for each device or surface only when its button is pressed.
export function callMedia({ local, sender, devices, changed }) {
  const sources = new Map();
  const busy = new Set();
  let open = true;

  function release(kind) {
    const source = sources.get(kind);
    if (!source) return;
    sources.delete(kind);
    source.track.stop();
    local.removeTrack(source.track);
  }

  function publish() {
    if (open) changed(sources.has('audio'), sources.get('video')?.device, busy);
  }

  async function toggle(device) {
    const kind = device === 'mic' ? 'audio' : 'video';
    if (!open || busy.has(kind)) return;
    const output = sender(kind);
    if (!output) return;
    busy.add(kind);
    publish();
    let track;
    try {
      if (sources.get(kind)?.device === device) {
        release(kind);
        await output.replaceTrack(null);
        return;
      }

      // Keep the current source if the chooser is canceled or switching fails.
      const stream = device === 'screen' ?
        await devices.getDisplayMedia({ video: true, audio: false }) :
        await devices.getUserMedia({ [kind]: true });
      for (const candidate of stream.getTracks()) {
        if (candidate.kind === kind && !track) track = candidate;
        else candidate.stop();
      }
      if (!track) throw new Error('No matching track was returned.');
      if (!open || track.readyState === 'ended') return;
      await output.replaceTrack(track);
      if (!open) return;
      release(kind);
      const next = { device, track };
      sources.set(kind, next);
      local.addTrack(track);
      const ended = () => {
        if (sources.get(kind) !== next) return;
        release(kind);
        // A pending switch will replace this ended track. Never detach its successor.
        if (!busy.has(kind)) void output.replaceTrack(null).catch(() => {});
        publish();
      };
      track.addEventListener('ended', ended, { once: true });
      if (track.readyState === 'ended') ended();
    } finally {
      if (track && sources.get(kind)?.track !== track) track.stop();
      busy.delete(kind);
      publish();
    }
  }

  function close() {
    open = false;
    release('audio');
    release('video');
  }
  return { toggle, close };
}
