import { callMedia } from './call-media.mjs';
import { createDirections, createGamePanel } from './directions.mjs';
import { readRoomInvite } from './invite.mjs';

const byId = id => document.getElementById(id);
// Preferences stay with this browser. Invites and room messages carry no appearance data.
function appearance() {
  const panel = document.querySelector('.appearance');
  const accent = byId('room-accent');
  const star = byId('room-star');
  const key = 'lucia.room.appearance';
  function refresh() {
    const color = accent.value;
    const [red, green, blue] = color.slice(1).match(/../g).map(hex => {
      const component = parseInt(hex, 16) / 255;
      return component <= .04045 ? component / 12.92 : ((component + .055) / 1.055) ** 2.4;
    });
    const darkInk = .2126 * red + .7152 * green + .0722 * blue >= .20;
    const style = document.documentElement.style;
    style.setProperty('--accent', color);
    style.setProperty('--mark', darkInk ? color : 'color-mix(in srgb, var(--accent), white 58%)');
    style.setProperty('--on-accent', darkInk ? '#071829' : '#ffffff');
    document.querySelector('.brand img').hidden = star.checked;
    document.querySelector('.brand svg').toggleAttribute('hidden', !star.checked);
  }
  function save() {
    refresh();
    try {
      localStorage.setItem(key, JSON.stringify({ color: accent.value, star: star.checked }));
    } catch { /* Private browsing can disable storage. */ }
  }
  try {
    const saved = JSON.parse(localStorage.getItem(key));
    if (/^#[0-9a-f]{6}$/i.test(saved?.color)) accent.value = saved.color;
    star.checked = saved?.star === true;
  } catch { /* Use the defaults. */ }
  refresh();
  accent.addEventListener('input', refresh);
  accent.addEventListener('change', save);
  star.addEventListener('change', save);
  byId('room-reset').addEventListener('click', () => {
    accent.value = accent.defaultValue;
    star.checked = false;
    save();
  });
  document.addEventListener('pointerdown', event => {
    if (!panel.contains(event.target)) panel.open = false;
  });
  panel.addEventListener('keydown', event => {
    if (event.key === 'Escape') {
      panel.open = false;
      panel.querySelector('summary').focus();
    }
  });
}
appearance();

const joinForm = byId('join');
const sessionPanel = byId('session');
const peerPicker = byId('peers');
const messageForm = byId('message');
const chat = byId('chat');
const status = byId('status');

let invite = readRoomInvite(location.hash);
if (invite) {
  history.replaceState(null, '', location.pathname + location.search);
  byId('room-fields').hidden = true;
  joinForm.elements.room.required = false;
  joinForm.elements.token.required = false;
  status.textContent = 'Invited to ' + invite.room;
}

function clearInvite() {
  invite = null;
  byId('room-fields').hidden = false;
  joinForm.elements.room.required = true;
  joinForm.elements.token.required = true;
}

let connection;
let call;
let incoming;
const directions = createDirections(post);
const game = createGamePanel(directions);
let peers = [];

async function post(state, operation, value) {
  const response = await fetch('/v1/rooms/' + encodeURIComponent(state.room) + '/' + operation, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json', Authorization: 'Bearer ' + (state.session ?? state.token) },
    body: JSON.stringify(value),
    signal: AbortSignal.timeout(5000),
  });
  const answer = await response.json();
  if (!response.ok) throw Object.assign(new Error(answer.error), { status: response.status });
  return answer;
}

function showPeers(next, localId) {
  peers = next;
  byId('members').textContent = next.map(peer => peer.name + (peer.id === localId ? " (you)" : "")).join(", ");
  const previous = peerPicker.value;
  peerPicker.replaceChildren();
  for (const peer of next) {
    if (peer.id === localId || !peer.callable) continue;
    peerPicker.add(new Option(peer.name, peer.id));
  }
  if (Array.from(peerPicker.options).some(option => option.value === previous)) peerPicker.value = previous;
  byId('call').disabled = !peerPicker.value || !!call || !!incoming;
}

function sendSignal(state, remoteId, signal) {
  return post(state, 'signal', { session: state.session, to: remoteId, signal });
}

function showDevices(mic = false, video, busy = new Set()) {
  for (const device of ['mic', 'camera', 'screen']) {
    const button = byId(device);
    const pressed = device === 'mic' ? mic : video === device;
    button.disabled = busy.has(device === 'mic' ? 'audio' : 'video');
    button.setAttribute('aria-pressed', String(pressed));
    button.textContent = device === 'screen' ? (pressed ? 'Stop sharing' : 'Share screen') :
      'Turn ' + device + (pressed ? ' off' : ' on');
  }
  byId('local').toggleAttribute('data-preview', !!video);
  byId('call-source').textContent = video === 'screen' ? 'Sharing your screen with this caller' :
    video === 'camera' ? 'Camera on' : 'Camera and screen sharing off';
}

function endCall(tellPeer) {
  const old = call;
  call = null;
  if (old) {
    old.media.close();
    old.pc.close();
    if (tellPeer && connection) {
      void sendSignal(connection, old.peer, { kind: 'hangup', call: old.id }).catch(() => {});
    }
  }
  byId('local').srcObject = null;
  byId('remote').srcObject = null;
  byId('remote').removeAttribute('data-video');
  byId('media').hidden = true;
  showDevices();
  byId('call-with').textContent = '';
  if (connection) showPeers(peers, connection.id);
}

function clearIncoming() {
  incoming = null;
  byId('incoming').hidden = true;
  if (connection) showPeers(peers, connection.id);
}

function makeCall(state, peer, id) {
  // Host candidates are enough on a shared network. A deployment can supply
  // TURN and STUN through an authenticated endpoint when it needs WAN calls.
  const pc = new RTCPeerConnection();
  const current = { pc, peer, id, candidates: [], outgoingCandidates: [],
    descriptionSent: false, local: new MediaStream() };
  call = current;
  current.media = callMedia({
    local: current.local, devices: navigator.mediaDevices, changed: showDevices,
    sender: kind => pc.getTransceivers().find(item => item.receiver.track.kind === kind)?.sender,
  });
  const name = peers.find(person => person.id === peer)?.name ?? 'Collaborator';
  byId('call-with').textContent = 'Call with ' + name;
  byId('screen').hidden = !navigator.mediaDevices?.getDisplayMedia;
  showDevices();
  byId('media').hidden = false;
  byId('local').srcObject = current.local;
  pc.ontrack = ({ track }) => {
    if (call !== current) return;
    const video = byId('remote');
    if (!video.srcObject) video.srcObject = new MediaStream();
    video.srcObject.addTrack(track);
    if (track.kind === 'video') {
      const visible = () => {
        if (call === current) video.toggleAttribute('data-video', !track.muted && video.videoWidth > 0);
      };
      track.onmute = visible;
      track.onunmute = visible;
      video.onresize = visible;
      visible();
    }
  };
  pc.onicecandidate = ({ candidate }) => {
    if (call !== current || !candidate) return;
    if (!current.descriptionSent) {
      current.outgoingCandidates.push(candidate.toJSON());
      return;
    }
    void sendSignal(state, peer, { call: id, kind: 'candidate', value: candidate.toJSON() })
      .catch(error => { status.textContent = error.message; });
  };
  pc.onconnectionstatechange = () => {
    if (call !== current) return;
    if (pc.connectionState === 'connected') status.textContent = 'Connected';
    if (pc.connectionState === 'failed') {
      status.textContent = 'The call could not connect.';
      endCall(true);
    }
  };
  showPeers(peers, state.id);
  return current;
}

async function shareDescription(state, current) {
  await sendSignal(state, current.peer,
    { kind: 'description', call: current.id, value: current.pc.localDescription });
  current.descriptionSent = true;
  for (const candidate of current.outgoingCandidates.splice(0)) {
    if (call !== current) return;
    await sendSignal(state, current.peer, { kind: 'candidate', call: current.id, value: candidate });
  }
}

async function setRemote(current, description) {
  await current.pc.setRemoteDescription(description);
  for (const candidate of current.candidates.splice(0)) await current.pc.addIceCandidate(candidate);
}

async function handleSignal(state, signal) {
  if (signal.kind === 'hangup') {
    if (call?.peer === signal.from && call.id === signal.call) endCall(false);
    if (incoming?.from === signal.from && incoming.call === signal.call) clearIncoming();
    return;
  }
  if (signal.kind === 'description' && signal.value?.type === 'offer') {
    if (call && call.peer === signal.from && state.id > signal.from) endCall(true);
    if (call || incoming) {
      await sendSignal(state, signal.from, { call: signal.call, kind: 'hangup' });
      return;
    }
    incoming = { ...signal, candidates: [] };
    const caller = peers.find(peer => peer.id === signal.from);
    byId('caller').textContent = (caller?.name || 'Collaborator') + ' is calling';
    byId('incoming').hidden = false;
    showPeers(peers, state.id);
    return;
  }
  if (incoming?.from === signal.from && incoming.call === signal.call && signal.kind === 'candidate') {
    if (incoming.candidates.length < 64) incoming.candidates.push(signal.value);
    return;
  }
  const current = call;
  if (!current || current.peer !== signal.from || current.id !== signal.call) return;
  if (signal.kind === 'description' && signal.value?.type === 'answer') {
    await setRemote(current, signal.value);
  } else if (signal.kind === 'candidate') {
    if (current.pc.remoteDescription) await current.pc.addIceCandidate(signal.value);
    else if (current.candidates.length < 64) current.candidates.push(signal.value);
  }
}

async function poll(state) {
  try {
    const answer = await post(state, 'sync', {
      session: state.session, sequence: ++state.sequence, cursor: null,
      receiveDirections: state.permissions.includes('directions'), ...game.request(), ...directions.inkRequest(),
      afterChat: state.afterChat, afterSignal: state.afterSignal, afterEdit: Number.MAX_SAFE_INTEGER,
    });
    if (connection !== state) return;
    showPeers(answer.peers, state.id);
    directions.sync(answer.directions);
    void game.sync(answer.gameView, answer.gameCursors);
    directions.live.sync(answer);
    if (call && !peers.some(peer => peer.id === call.peer)) endCall(false);
    if (incoming && !peers.some(peer => peer.id === incoming.from)) clearIncoming();
    for (const message of answer.chat) {
      const item = document.createElement('li');
      const name = document.createElement('strong');
      name.textContent = message.author;
      item.append(name, ' ' + message.text);
      chat.append(item);
      while (chat.children.length > 128) chat.firstElementChild.remove();
      chat.scrollTop = chat.scrollHeight;
      state.afterChat = message.number;
    }
    for (const signal of answer.signals) {
      try {
        await handleSignal(state, signal);
      } catch (error) {
        status.textContent = error.message;
      }
      state.afterSignal = signal.number;
    }
  } catch (error) {
    if (connection !== state) return;
    status.textContent = error.message;
    if (error.status === 401 || error.status === 403 || error.status === 404) await leave(false);
  }
  if (connection === state) setTimeout(() => void poll(state), Math.min(game.delay(), directions.live.delay()));
}

async function leave(tellRelay) {
  const state = connection;
  connection = null;
  directions.leave();
  game.leave();
  directions.live.leave();
  endCall(false);
  clearIncoming();
  chat.replaceChildren();
  clearInvite();
  joinForm.hidden = false;
  sessionPanel.hidden = true;
  byId('members').textContent = '';
  if (tellRelay && state) {
    await post(state, 'leave', { session: state.session }).catch(() => {});
  }
}

joinForm.addEventListener('submit', async event => {
  event.preventDefault();
  const data = new FormData(joinForm);
  const button = joinForm.querySelector('button');
  button.disabled = true;
  try {
    const options = invite ?? { room: data.get('room'), token: data.get('token') };
    const session = await post(options, 'join', { name: data.get('name'), callable: !!globalThis.RTCPeerConnection });
    connection = { ...options, ...session, sequence: 0, afterChat: 0, afterSignal: 0 };
    const grants = session.permissions;
    game.join(connection);
    directions.live.join(connection);
    if (grants.includes('directions') && session.role !== 'host') directions.join(connection);
    byId('call').parentElement.firstElementChild.hidden = !grants.includes('calls');
    byId('call').hidden = !grants.includes('calls');
    messageForm.hidden = !grants.includes('chat');
    chat.hidden = !grants.includes('chat');
    clearInvite();
    joinForm.elements.token.value = '';
    joinForm.hidden = true;
    sessionPanel.hidden = false;
    status.textContent = 'Joined';
    void poll(connection);
  } catch (error) {
    if (error.status === 401 || error.status === 404) clearInvite();
    status.textContent = error.message;
  } finally {
    button.disabled = false;
  }
});

messageForm.addEventListener('submit', async event => {
  event.preventDefault();
  if (!connection) return;
  const field = messageForm.elements.text;
  const original = field.value;
  try {
    await post(connection, 'chat', { session: connection.session, text: original });
    if (field.value === original) field.value = '';
  } catch (error) {
    status.textContent = error.message;
  }
});

byId('call').addEventListener('click', async () => {
  const state = connection;
  if (!state || !peerPicker.value || call || incoming) return;
  try {
    const current = makeCall(state, peerPicker.value, crypto.randomUUID());
    current.pc.addTransceiver('audio', { direction: 'sendrecv' });
    current.pc.addTransceiver('video', { direction: 'sendrecv' });
    await current.pc.setLocalDescription(await current.pc.createOffer());
    await shareDescription(state, current);
  } catch (error) {
    status.textContent = error.message;
    endCall(false);
  }
});

byId('accept').addEventListener('click', async () => {
  const state = connection;
  const offer = incoming;
  if (!state || !offer || call) return;
  clearIncoming();
  try {
    const current = makeCall(state, offer.from, offer.call);
    current.candidates = offer.candidates;
    await setRemote(current, offer.value);
    for (const transceiver of current.pc.getTransceivers()) transceiver.direction = 'sendrecv';
    await current.pc.setLocalDescription(await current.pc.createAnswer());
    await shareDescription(state, current);
  } catch (error) {
    status.textContent = error.message;
    endCall(true);
  }
});

byId('decline').addEventListener('click', () => {
  const offer = incoming;
  clearIncoming();
  if (offer && connection) {
    void sendSignal(connection, offer.from, { kind: 'hangup', call: offer.call }).catch(() => {});
  }
});

for (const device of ['mic', 'camera', 'screen']) {
  byId(device).addEventListener('click', async () => {
    const current = call;
    if (!current) return;
    try {
      await current.media.toggle(device);
      if (current === call) status.textContent = 'Connected';
    } catch (error) {
      if (current === call) status.textContent = error.name === 'NotAllowedError' ?
        'Sharing was canceled or permission was denied.' : error.message;
    }
  });
}
byId('hangup').addEventListener('click', () => endCall(true));
byId('leave').addEventListener('click', () => void leave(true));
addEventListener('pagehide', () => void leave(false));
