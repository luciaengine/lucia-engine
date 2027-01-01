import assert from 'node:assert/strict';
import test from 'node:test';
import { readFile } from 'node:fs/promises';

const code = await readFile(new URL('../../Managed/Scripting.Web/EditorHost/main.mjs', import.meta.url), 'utf8');
const make = new Function(code.slice(code.indexOf('function versionBridge(')) + '\nreturn versionBridge;')();
const packet = { record: '{}', identity: '1'.repeat(64), count: 1 };

function instance(role) {
  const events = [];
  let restores = 0;
  let frames = 0;
  const session = { running: false, loading: false, capture: async () => packet,
    restore: async value => { ++restores; return value === packet; } };
  const b = make(session, () => { ++frames; }, role, e => events.push(e));
  return { b, session, events, frames: () => frames, restores: () => restores };
}

test('original never accepts a record and schedules exactly once when resumed', async () => {
  const {b, events, frames, restores} = instance('original');
  b.command({type: 'prepare', packet});
  assert.equal(b.pending, false);
  b.command({type: 'park', capture: true});
  assert(!b.parked && b.pending);
  await b.boundary();
  assert(b.parked);
  assert.deepEqual(events, [{type: 'parked', packet}]);
  b.command({type: 'resume'});
  b.command({type: 'resume'});
  assert.equal(frames(), 1);
  assert.equal(restores(), 0);
});

test('preview waits for Play, applies at the boundary, and refuses a second import', async () => {
  const {b, events, restores, session} = instance('preview');
  b.command({type:'prepare', packet});
  assert(!b.pending);
  session.running = true;
  assert(b.pending);
  await b.boundary();
  assert(!b.pending && !b.parked);
  b.command({type:'prepare', packet});
  assert.equal(restores(), 1);
  assert.deepEqual(events, [{type:'waiting'}, {type:'restored'}]);
});

test('rejects oversized records and freezes an incompatible receiver', async () => {
  const one = instance('preview');
  one.b.command({type:'prepare', packet: {...packet,record:'x'.repeat(1048577)}});
  assert.deepEqual(one.events, [{type:'failed'}]);
  const two = instance('preview');
  two.b.command({type:'prepare', packet: {...packet}});
  two.session.running = true;
  await two.b.boundary();
  assert(two.b.parked);
  assert.deepEqual(two.events.at(-1), {type:'failed'});
});

test('a late callback cannot park the original after a timeout and recovery', async () => {
  const { b, session, events, frames } = instance('original');
  let done;
  session.capture = () => new Promise(resolve => { done = resolve; });
  b.command({type: 'park', capture: true});
  const capture = b.boundary();
  b.command({type: 'resume'});
  done(packet);
  await capture;
  assert(!b.pending && !b.parked);
  assert.deepEqual(events, []);
  assert.equal(frames(), 0);
});

test('preloading leaves the original running and captures only once, on explicit switch', async () => {
  const { mount } = await import('./web_session.mjs');
  const html = await readFile(new URL('web_session.html', import.meta.url), 'utf8');
  const el = {};
  for (const [, id] of html.matchAll(/\bid="([^"]+)"/g)) el[id] = {dataset:{}};
  const frames = [];
  const commands = [];
  let receive;
  const view = { setTimeout, clearTimeout, addEventListener(type, cb) { receive = cb; } };
  const doc = { getElementById: id => el[id], createElement: () => ({
    contentWindow: {}, focus() {}, remove() { frames.splice(frames.indexOf(this),1); }
  }) };
  el.stage.append = frame => {
    frames.push(frame);
    const origin = new URL(frame.src).origin;
    const source = frame.contentWindow;
    const role = frames.length === 1 ? 'original' : 'preview';
    const port = {
      close() {},
      postMessage(message) {
        commands.push([role,message.type,message.capture]);
        if (role === 'preview' && message.type === 'prepare') assert.equal(message.packet, packet);
        const type = {park:'parked', resume:'active', prepare:'waiting'}[message.type];
        queueMicrotask(() => port.onmessage({data:{type,packet:message.capture ? packet : null}}));
      }
    };
    const envelope = {data:'lucia-versions/1',source,origin,ports:[port]};
    const bad = {};
    receive({...envelope, origin:'http://example.invalid', ports:[bad]});
    receive({...envelope, source:{}, ports:[bad]});
    assert.equal(bad.onmessage, undefined);
    receive(envelope);
    frame.port = port;
  };
  await mount({project:'Test',original:{url:'http://127.0.0.1:8000/a',revision:'a'},
    preview:{url:'http://127.0.0.1:8001/b',revision:'b'}}, doc, view);
  assert(!el.warm.hidden && !el.switch.disabled);
  await el.warm.onclick();
  assert.equal(el.switch.textContent, 'Try preview');
  assert(!frames[0].inert && frames[1].inert);
  assert.deepEqual(commands,[['preview','park',undefined]]);
  await el.switch.onclick();
  assert.deepEqual(commands.slice(1),[
    ['preview','resume',undefined],['original','park',true],['preview','prepare',undefined]
  ]);
  assert(frames[0].inert && !frames[1].inert);
  frames[1].port.onmessage({data:{type:'restored'}});
  assert.match(el.state.textContent, /Transferred 1 script system/);
  await el.switch.onclick();
  await el.switch.onclick();
  assert.equal(commands.filter(([, , capture]) => capture).length, 1);
  frames[1].port.onmessage({data:{type:'failed'}});
  assert.equal(frames.length,1);
  assert.equal(el.switch.textContent,'Try preview');
  assert(!frames[0].inert && !el.warm.hidden);
});

test('preview identity includes paths, contents and selected project, independent of object order', async () => {
  const identity = new Function('location', code.slice(code.indexOf('async function scriptIdentity('),
    code.indexOf('function connectVersions(')) + '\nreturn scriptIdentity;');
  const query = {search:'?project=/project/Lake&scene=Pier'};
  const hash = identity(query);
  const a = JSON.stringify({A:'1',B:'2'});
  const expected = await hash(a);
  assert.equal(await hash(JSON.stringify({B:'2',A:'1'})),expected);
  assert.notEqual(await hash(JSON.stringify({C:'1',B:'2'})),expected);
  assert.notEqual(await hash(JSON.stringify({A:'1',B:'3'})),expected);
  query.search = '?project=/project/Mountain&scene=Pier';
  assert.notEqual(await hash(a),expected);
});
function playing(role, initial = 2) {
  const events = [], calls = [];
  let status = initial;
  const scene = JSON.stringify({scene:'Lake',draft:'digest',gameplay:{tick:86,spawns:{boat:{}},contacts:[{}],untagged:2,entities:{boat:{body:{}},pier:{}}}});
  const world = {
    status: () => status,
    start() { calls.push('start'); status = 1; return true; },
    capture() { calls.push('capture'); return scene; },
    restore(record) { calls.push('restore'); return record === scene; },
  };
  const session = {running:false,loading:false,capture:async()=>null,restore:async()=>false};
  const b = make(session, () => calls.push('frame'), role, data => events.push(data), world);
  return {events,calls,world,session,b,scene,set: value => { status = value; }};
}

test('Play signal and scene-only transfer need no script runner', async () => {
  const original = playing('original');
  assert(original.b.pending);
  await original.b.boundary();
  assert.deepEqual(original.events, [{type:'play',playing:true}]);
  assert(!original.b.parked);
  original.b.command({type:'park',capture:true,native:true});
  await original.b.boundary();
  const {packet} = original.events.at(-1);
  assert.equal(packet.world, original.scene);
  assert.equal(original.b.parked,true);
  const target = playing('preview', 0);
  target.b.command({type:'prime'});
  await target.b.boundary();
  assert.deepEqual(target.calls,['start']);
  await target.b.boundary();
  assert(!target.b.parked);
  target.set(2);
  await target.b.boundary();
  assert(target.b.parked);
  assert.equal(target.events.at(-1).type,'primed');
  await target.b.command({type:'activate',packet});
  assert.deepEqual(target.calls,['start','restore','frame']);
  assert.equal(target.events.at(-1).type,'active');
  assert(!target.b.parked);
});

test('a late scene controller can start Play, but leaving Play during startup fails closed', async () => {
  const t = playing('preview', -1);
  t.b.command({type:'prime'});
  await t.b.boundary();
  t.set(1);
  await t.b.boundary();
  assert.deepEqual(t.calls,[]);
  assert.deepEqual(t.events,[]);
  t.set(0);
  await t.b.boundary();
  assert.deepEqual(t.calls,['start']);
  t.set(0);
  await t.b.boundary();
  assert(t.b.parked);
  assert.deepEqual(t.events,[{type:'failed'}]);
});

test('preview waits for scripts, restores the scene before script state, and only imports once', async () => {
  const t = playing('preview', 0);
  t.b.command({type:'prime'});
  await t.b.boundary();
  t.set(2);
  t.session.loading = true;
  await t.b.boundary();
  assert(!t.b.parked);
  t.session.loading = false;
  t.session.running = true;
  t.session.restore = async () => { t.calls.push('scripts'); return true; };
  await t.b.boundary();
  assert(t.b.parked);
  const command = {type:'activate',packet:{...packet,world:t.scene}};
  await t.b.command(command);
  await t.b.command(command);
  assert.deepEqual(t.calls,['start','restore','scripts','frame']);
  assert.equal(t.session.holdTicks,false);
});

test('refused scene never runs a managed restore or schedules a preview frame', async () => {
  const t = playing('preview', 0);
  t.b.command({type:'prime'});
  await t.b.boundary();
  t.session.running = true;
  t.set(2);
  await t.b.boundary();
  t.session.restore = async () => { t.calls.push('scripts'); return true; };
  await t.b.command({type:'activate',packet:{...packet,world:'wrong'}});
  assert.deepEqual(t.calls,['start','restore']);
  assert(t.b.parked);
  assert.equal(t.events.at(-1).type,'failed');
});
test('automatic preview starts Play behind the original and switches with one activation', async () => {
    const { mount } = await import('./web_session.mjs');
    const html = await readFile(new URL('web_session.html', import.meta.url), 'utf8');
    const el = {};
    for (const [markup, id] of html.matchAll(/<[^>]*\bid="([^"]+)"[^>]*>/g))
        el[id] = {dataset:{}, checked:markup.includes(' checked')};
    const frames = [], commands = [];
    let receive;
    const view = { setTimeout, clearTimeout, addEventListener(type, cb) { receive = cb; } };
    const doc = { getElementById: id => el[id], createElement: () => ({
        contentWindow: {}, focus() {this.focused = (this.focused || 0) + 1;}, remove() {frames.splice(frames.indexOf(this),1);}
    }) };
    el.stage.append = frame => {
        frames.push(frame);
        const role = frames.length === 1 ? 'original' : 'preview';
        const game = playing(role, role === 'original' ? 2 : 0);
        const port = {
            close() {},
            async postMessage(message) {
                commands.push([role,message.type]);
                await game.b.command(message);
                if (game.b.pending) await game.b.boundary();
                if (message.type === 'prime') {
                    game.set(2);
                    await game.b.boundary();
                }
                for (const data of game.events.splice(0)) port.onmessage({data});
            }
        };
        receive({data:'lucia-versions/2',source:frame.contentWindow,origin:new URL(frame.src).origin,ports:[port]});
        frame.port = port;
        frame.game = game;
    };
    await mount({project:'Test',original:{url:'http://127.0.0.1:8000/a',revision:'a'},
        preview:{url:'http://localhost:8001/b',revision:'b'}}, doc, view);
    const signal = () => frames[0].port.onmessage({data:{type:'play',playing:true}});
    el.auto.checked = false;
    signal();
    assert.equal(frames.length,1);
    el.auto.checked = true;
    el.auto.onchange();
    signal();
    await new Promise(resolve => setImmediate(resolve));
    assert.deepEqual(commands,[['original','warming'],['preview','prime'],['original','warming']]);
    assert(!frames[0].game.b.warming);
    assert(!frames[0].game.b.parked && frames[1].game.b.parked);
    assert.equal(frames[0].focused,1,'background startup must not reset focus');
    assert(frames[1].inert && !el.switch.disabled);
    await el.switch.onclick();
    assert.deepEqual(commands.slice(3),[['original','park'],['preview','activate']]);
    assert(frames[0].inert && !frames[1].inert);
    assert.match(el.state.textContent,/Tick 86.*2 objects.*1 body.*1 spawned.*1 contact.*2 local only.*Unsaved edits/);
    await el.switch.onclick();
    assert(!frames[0].inert && frames[1].inert);
    assert.equal(frames[1].game.calls.filter(x=>x==='restore').length,1);
});

test('follow the watcher during Play, keep a visited preview pinned and take the next after discard', async () => {
    const { mount } = await import('./web_session.mjs');
    const html = await readFile(new URL('web_session.html', import.meta.url), 'utf8');
    const el = {};
    for (const [markup, id] of html.matchAll(/<[^>]*\bid="([^"]+)"[^>]*>/g))
        el[id] = {dataset:{}, checked:markup.includes(' checked')};
    const frames = [], listeners = {}, jobs = [];
    let poll, version, claims = 0;
    const view = {
        setTimeout(callback, timeout) { if (timeout === 3000) poll = callback; },
        clearTimeout() {}, crypto,
        addEventListener(type, cb) { listeners[type] = cb; },
        async fetch(path, options) {
            assert.equal(path, 'publication');
            const action = options.headers['X-Lucia-Action'];
            const info = version ? {version,state:'ready'} : {state:'building'};
            if (action === 'load') {
                claims++;
                info.preview = {url:'http://localhost:8112/' + version,revision:version};
            }
            return {ok:true,json:async()=>info};
        }
    };
    const doc = {getElementById: id => el[id], createElement:()=>({
        contentWindow:{}, focus(){}, remove(){frames.splice(frames.indexOf(this),1);}
    })};
    el.stage.append = frame => {
        frames.push(frame);
        const port = {close() {},postMessage(msg) {
            if (msg.type === 'warming') return;
            jobs.push(msg.type);
            const next = {prime:'primed',park:'parked',activate:'active',resume:'active'}[msg.type];
            const world = JSON.stringify({gameplay:{tick:4,entities:{}}});
            queueMicrotask(()=>port.onmessage({data:{type:next,packet:{world}}}));
        }};
        listeners.message({data:'lucia-versions/2',source:frame.contentWindow,
            origin:new URL(frame.src).origin,ports:[port]});
        frame.port = port;
    };
    await mount({project:'Lake',original:{url:'http://127.0.0.1:8000/a',revision:'a'},follow:true}, doc, view);
    frames[0].port.onmessage({data:{type:'play',playing:true}});
    assert.equal(frames.length,1);
    assert(el.switch.disabled);
    version = 'b';
    await poll();
    await new Promise(resolve=>setImmediate(resolve));
    assert.deepEqual(jobs,['prime']);
    assert.equal(frames[1].src,'http://localhost:8112/b');
    await el.switch.onclick();
    await el.switch.onclick();
    version = 'c';
    await poll();
    assert.equal(claims,1);
    assert.equal(el.switch.textContent,'Resume preview');
    el.discard.onclick();
    el.discard.onclick();
    await poll();
    await new Promise(resolve=>setImmediate(resolve));
    assert.equal(frames.length,2);
    assert.equal(frames[1].src,'http://localhost:8112/c');
    assert.equal(claims,2);
    assert.equal(jobs.filter(x=>x==='prime').length,2);
});

test('preview startup races one timer against rendering and never runs a frame twice', async () => {
    const schedule = new Function(code.slice(code.indexOf('function scheduleDuringPreview('),
        code.indexOf('async function downloadAssemblies(')) + 'return scheduleDuringPreview;')();
    for (const timerFirst of [true,false]) {
        let timer, render, frames = 0;
        const cancelled = [];
        schedule(() => ++frames, {
            requestAnimationFrame(fn) { render = fn; return 2; },
            setTimeout(fn, ms) { assert.equal(ms, 17); timer = fn; return 3; },
            cancelAnimationFrame(id) { cancelled.push(id); },
            clearTimeout(id) { cancelled.push(id); },
        });
        (timerFirst ? timer : render)();
        (timerFirst ? render : timer)();
        assert.equal(frames,1);
        assert.deepEqual(cancelled,[3,2]);
    }
    const original = playing('original');
    const preview = playing('preview');
    for (const game of [original,preview]) {
        await game.b.boundary();
        assert(!game.b.warming);
        game.b.command({type:'warming',enabled:true});
        assert.equal(game.b.warming,game === original);
        game.b.command({type:'warming',enabled:false});
        assert(!game.b.warming);
    }
});

test('the fallback counts time spent on the current tick and always yields', () => {
    const schedule = new Function(code.slice(code.indexOf('function scheduleDuringPreview('),
        code.indexOf('async function downloadAssemblies(')) + 'return scheduleDuringPreview;')();
    for (const [work,wait] of [[5,12],[9,8],[24,4]]) {
        const view = {performance:{now:()=>200+work}, requestAnimationFrame:()=>1,
            setTimeout(fn,ms){assert.equal(ms,wait);}};
        schedule(()=>{},view,200);
    }
});

test('the original remains active during draft staging and the recipient recovers before Play', async () => {
    const source = playing('original');
    const target = playing('preview', 0);
    const draft = JSON.stringify({source:'edited scene'});
    source.world.draft = () => draft;
    source.b.command({type:'draft'});
    assert(source.b.pending && !source.b.parked);
    await source.b.boundary();
    assert.deepEqual(source.events,[{type:'draft', draft}]);
    assert(!source.b.parked && !source.b.warming);
    target.world.applyDraft = data => { assert.equal(data,draft); target.calls.push('recover'); return true; };
    target.b.command({type:'prime',draft});
    assert.deepEqual(target.calls,[]);
    await target.b.boundary();
    assert.deepEqual(target.calls,['recover']);
    await target.b.boundary();
    assert.deepEqual(target.calls,['recover','start']);
    target.set(2);
    await target.b.boundary();
    assert(target.b.parked);
    assert.deepEqual(target.events,[{type:'primed'}]);
});

test('edit-only handoff applies unsaved changes without entering Play',async () => {
    const source=playing('original',0), target=playing('preview',0);
    source.world.draft=()=> 'first';
    source.b.command({type:'park',capture:true});
    await source.b.boundary();
    assert(source.b.parked);
    const {packet}=source.events[0];
    assert.deepEqual(packet,{draft:'first'});
    target.world.applyDraft = text => { target.calls.push(text); return true; };
    target.b.command({type:'prepare',draft:packet.draft});
    await target.b.boundary();
    assert.deepEqual(target.events,[{type:'active'}]);
    assert.deepEqual(target.calls,['first']);
    target.b.command({type:'prepare',draft:'late'});
    assert.deepEqual(target.calls,['first']);
});

test('unreadable, oversized and rejected edits cannot start a second game',async () => {
    for (const draft of ['', 'x'.repeat(16*1024*1024+1),'does not match']) {
        const target = playing('preview',0);
        target.world.applyDraft=()=> false;
        target.b.command({type:'prime',draft});
        await target.b.boundary();
        assert(target.b.parked);
        assert.deepEqual(target.calls,[]);
        assert.deepEqual(target.events,[{type:'failed'}]);
    }
    const original = playing('original');
    original.world.draft = () => '';
    original.b.command({type:'draft'});
    await original.b.boundary();
    assert.deepEqual(original.events,[{type:'failed'}]);
    assert(!original.b.parked);
});

test('a hidden preview ticks through skipped draws and renders immediately on activation', async () => {
    const draw = new Function('live', 'Module', 'performance', 'projects',
        `const foreground = null, isWebKit = false, deliverWebKitInput = null;
        const scriptSession = {runPending() {}}, webKitContext = null, recovery = null;
        function scheduleFrame() {}
        function report(error) { throw error; }
        ` + code.slice(code.indexOf('let nextWarmDraw'), code.indexOf('    function scheduleFrame(')) +
        'return frame;');
    const requests = [];
    let now = 0, closed = 0, running = true;
    const live = {preparing:true, failed() {}};
    const frame = draw(live, {ccall(method, type, args, [skip]) {
        assert.equal(method, 'GeTickEditor');
        requests.push(skip);
        if (!skip) now += 240;
        return running;
    }}, {now:()=>now}, {close() { ++closed; }});
    for (let i = 0; i < 7; ++i) await frame();
    assert.deepEqual(requests.splice(0), Array(7).fill(true));
    for (now of [0, 265, 290, 389, 390, 655]) await frame();
    live.preparing = false;
    await frame();
    assert.deepEqual(requests,[false, true, true, true, false, true, false]);
    live.parked = true;
    await frame();
    assert.equal(closed, 0, 'parking preserves the project lock');
    running = false;
    await frame();
    assert.equal(closed, 1, 'only a stopped editor releases the lock');
});

test('preview GPU probes start at half budget and use a shorter first retry',async () => {
    const queue = new Function(code.slice(code.indexOf('function previewQueue('),
        code.indexOf('function scheduleDuringPreview(')) + 'return previewQueue;')();
    let count = 0, finish, lose;
    const gpu = {onSubmittedWorkDone() {
        ++count;
        return new Promise((resolve,reject)=>{finish = resolve; lose = reject;});
    }};
    const busy = queue({getContext:()=>({getConfiguration:()=>({device:{queue:gpu}})})});
    assert(!busy.deferDraw(0));
    busy.submitted(4); busy.submitted(7.99);
    assert.equal(count,0);
    assert(!busy.deferDraw(0));
    busy.submitted(8, 20);
    assert(busy.deferDraw(43));
    assert(!busy.deferDraw(44));
    busy.submitted(3, 44);
    assert(busy.deferDraw(91));
    assert(!busy.deferDraw(92));
    assert.equal(count,1);
    finish();
    await Promise.resolve();
    assert(!busy.deferDraw(45));
    count = 0;
    busy.submitted(16, 100);
    assert(busy.deferDraw(147));
    assert(!busy.deferDraw(148));
    busy.submitted(2, 150);
    assert(busy.deferDraw(245));
    assert(!busy.deferDraw(246));
    busy.submitted(18, 264);
    assert(busy.deferDraw(359));
    assert(!busy.deferDraw(360));
    busy.submitted(2, 362);
    busy.submitted(2, 460);
    assert(busy.deferDraw(555));
    assert(!busy.deferDraw(556));
    assert.equal(count,1);
    assert(busy.deferDraw(0));
    finish();
    await Promise.resolve();
    assert(!busy.deferDraw(0));
    busy.submitted(21);
    assert.equal(count,2);
    lose(new Error('device lost'));
    await Promise.resolve();
    assert(!busy.deferDraw(0));
    const absent=queue({getContext:()=>null});
    absent.submitted(17);
    assert(!absent.deferDraw(0));
});

test('a late script edit travels on switch and remains separate from the prewarmed scene', async () => {
    const source = playing('original');
    const target = playing('preview', 0);
    const text = JSON.stringify([{path:'Player.cs',base:'original',text:'unsaved'}]);
    source.world.draft = () => '{}';
    source.world.buffers = () => { throw new Error('too early'); };
    source.b.command({type:'draft'});
    await source.b.boundary();
    assert.equal(source.events.at(-1).type,'draft');
    assert(target.b.preparing && !source.b.preparing);
    target.b.command({type:'prime'});
    await target.b.boundary();
    target.set(2);
    await target.b.boundary();
    assert(!target.b.preparing && target.b.parked);
    source.world.buffers = () => text;
    source.b.command({type:'park',capture:true,native:true});
    await source.b.boundary();
    const {packet} = source.events.at(-1);
    assert.equal(packet.buffers,text);
    target.world.applyBuffers = value => { target.calls.push('edit'); return value === text; };
    await target.b.command({type:'activate',packet});
    assert.deepEqual(target.calls,['start','restore','edit','frame']);
    assert(!target.b.preparing && !target.b.parked);
});

test('a buffer-only switch needs no dirty scene and rejects conflicts or oversized buffers', async () => {
    for (const [buffers,ok] of [['valid',true],['conflict',false],['x'.repeat(2*1024*1024+1),false]]) {
        const target = playing('preview',0);
        target.world.applyDraft = () => { throw new Error('No scene edits'); };
        target.world.applyBuffers = record => record === 'valid';
        target.b.command({type:'prepare',buffers});
        if (target.b.pending) await target.b.boundary();
        assert.equal(target.events.at(-1).type,ok ? 'active':'failed');
        assert.deepEqual(target.calls,[]);
    }
    const source = playing('original',0);
    source.world.draft = () => '{}';
    source.world.buffers = () => 'valid';
    source.b.command({type:'park',capture:true});
    await source.b.boundary();
    assert.deepEqual(source.events.at(-1).packet,{buffers:'valid'});
});
