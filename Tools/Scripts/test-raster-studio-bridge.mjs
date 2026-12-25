import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const bridgePath = path.resolve(__dirname, '../../Packages/raster-studio/Assets/WebApp/lucia-bridge.js');
const bridgeCode = fs.readFileSync(bridgePath, 'utf8');

class FakeBlob {
	constructor(bytes, options = {}) {
		this.bytes = Buffer.from(bytes);
		this.type = options.type || 'application/octet-stream';
	}
}

class FakeFileReader {
	readAsDataURL(blob) {
		queueMicrotask(() => {
			this.result = `data:${blob.type};base64,${blob.bytes.toString('base64')}`;
			if (this.onload) this.onload();
		});
	}
}

class FakeAnchor {
	constructor(href, download) {
		this.href = href;
		this._download = download;
		this.nativeClicks = 0;
	}
	getAttribute(name) {
		if (name === 'download') return this._download;
		if (name === 'href') return this.href;
		return null;
	}
	click() {
		this.nativeClicks++;
	}
}

function createHarness({ location, webkit, chrome, manifestResponse, dirty = false, file = null }) {
	const blobs = new Map();
	let urlCounter = 0;
	const alerts = [];
	const markedSaved = [];
	const insertedLayers = [];
	const bodyClasses = new Set(['theme-light']);

	const URLMock = {
		createObjectURL(obj) {
			const url = `blob:test/${++urlCounter}`;
			blobs.set(url, obj);
			return url;
		},
		revokeObjectURL(url) {
			blobs.delete(url);
		}
	};

	const window = {
		location,
		webkit,
		chrome,
		fetch: async (url) => {
			if (url === 'models/ai-models.json' && manifestResponse) {
				return { ok: true, json: async () => manifestResponse };
			}
			return { ok: false, json: async () => ({}) };
		},
		alertify: { alert(title, msg) { alerts.push({ title, msg }); } },
		AppConfig: { WIDTH: 640, HEIGHT: 480, layers: [{ id: 1 }], TOOL: { name: 'brush' }, ai_models: {} },
		GUI: {
			GUI_tools: { active_tool: 'brush' },
			modules: {
				'image/remove_background': {
					called: 0,
					async remove_background() { this.called++; return 'ran-bg'; },
					async select_subject() { this.called++; return 'ran-subject'; }
				}
			}
		},
		Layers: {
			async insert(layer) { insertedLayers.push(layer); }
		},
		State: {
			action_history: dirty ? [{ action_id: 'edit' }] : [],
			action_history_index: dirty ? 1 : 0
		},
		setDirty(v) { dirty = v; },
		DocumentFile: {
			file,
			default_title: 'miniPaint',
			has_unsaved_changes() { return dirty; },
			get_last_change() { return dirty ? { action_id: 'edit' } : null; },
			mark_saved(f) { markedSaved.push(f); dirty = false; }
		},
		miniPaint: {
			ready: Promise.resolve(),
			on_save: null,
			async save() {
				const blob = new FakeBlob(Buffer.from('\x89PNG\r\n\x1a\nTEST'), { type: 'image/png' });
				await this.on_save({ blob, name: (file && file.name) || 'image.png' });
				window.DocumentFile.mark_saved(file);
			}
		}
	};

	const document = {
		readyState: 'complete',
		cookie: '',
		title: 'miniPaint',
		body: {
			classList: {
				add: (...xs) => xs.forEach((x) => bodyClasses.add(x)),
				remove: (...xs) => xs.forEach((x) => bodyClasses.delete(x)),
				contains: (x) => bodyClasses.has(x)
			},
			get className() { return [...bodyClasses].join(' '); }
		},
		createElement(tag) {
			assert.equal(tag, 'canvas');
			return {
				width: 0,
				height: 0,
				getContext: () => ({ fillStyle: '', fillRect() {} }),
				toDataURL: () => 'data:image/png;base64,iVBORw0KGgo='
			};
		},
		addEventListener() {}
	};

	const context = {
		window,
		document,
		Blob: FakeBlob,
		FileReader: FakeFileReader,
		HTMLAnchorElement: FakeAnchor,
		URL: URLMock,
		Set, Map, Promise, Error, Object, Array, Number, Boolean, String, Math, JSON, Date, console,
		queueMicrotask,
		setTimeout, clearTimeout
	};
	vm.runInNewContext(bridgeCode, context, { filename: 'lucia-bridge.js' });
	return { window, document, URLMock, FakeAnchor, alerts, markedSaved, insertedLayers, bodyClasses };
}

async function flush() {
	await new Promise((r) => setTimeout(r, 15));
}

async function testWebView2Windows() {
	const listeners = new Set();
	const sent = [];
	const webview = {
		addEventListener(name, fn) { if (name === 'message') listeners.add(fn); },
		removeEventListener(name, fn) { if (name === 'message') listeners.delete(fn); },
		postMessage(msg) {
			sent.push(msg);
			queueMicrotask(() => {
				if (msg.kind === 'save') {
					const reply = msg.payload.filename === 'cancel.png'
						? { id: msg.id, value: null }
						: msg.payload.filename === 'fail.png'
							? { id: msg.id, error: 'Disk full' }
							: { id: msg.id, value: msg.payload.filename };
					for (const fn of [...listeners]) fn({ data: reply });
				} else if (msg.kind === 'confirm') {
					const choice = msg.payload === 'cancel.psd' ? 'cancel'
						: msg.payload === 'save.psd' ? 'save' : 'discard';
					for (const fn of [...listeners]) fn({ data: { id: msg.id, value: choice } });
				}
			});
		}
	};

	const h = createHarness({
		location: { protocol: 'https:', host: 'lucia-editor.invalid', origin: 'https://lucia-editor.invalid' },
		chrome: { webview },
		manifestResponse: {
			runtimeInstalled: true,
			background: { url: 'models/background.onnx', size: 123, sha256: 'abc', host: null, output: 'output', input_size: 1024 }
		},
		dirty: true,
		file: { name: 'texture.psd' }
	});
	await flush();

	// Theme & offline AI manifest loaded
	assert.equal(h.bodyClasses.has('theme-dark'), true);
	assert.equal(h.window.AppConfig.ai_models.background.url, 'models/background.onnx');
	assert.equal(h.window.AppConfig.ai_models.background.host, null);

	// Inspect command reports bridge + AI state as a plain object (required by WKWebView/WebKitGTK/WebView2)
	const info = h.window.luciaDocumentCommand({ operation: 'inspect' });
	assert.equal(typeof info, 'object');
	assert.equal(info.ready, true);
	assert.equal(info.hasSaveBridge, true);
	assert.equal(info.dirty, true);
	assert.equal(info.aiRuntimeInstalled, true);
	assert.equal(info.aiBackgroundInstalled, true);

	// Save PNG via on_save
	const pngBlob = new FakeBlob(Buffer.from('png-bytes'), { type: 'image/png' });
	const savedName = await h.window.miniPaint.on_save({ blob: pngBlob, name: 'albedo.png' });
	assert.equal(savedName, 'albedo.png');
	assert.equal(sent[0].kind, 'save');
	assert.equal(sent[0].payload.filename, 'albedo.png');
	assert.equal(Buffer.from(sent[0].payload.contents, 'base64').toString(), 'png-bytes');

	// Save cancel rejects cleanly
	await assert.rejects(
		() => h.window.miniPaint.on_save({ blob: pngBlob, name: 'cancel.png' }),
		/cancelled/i
	);

	// Save error propagates
	await assert.rejects(
		() => h.window.miniPaint.on_save({ blob: pngBlob, name: 'fail.png' }),
		/Disk full/
	);

	// FileSaver blob anchor click interception (PSD)
	const psdBlob = new FakeBlob(Buffer.from('8BPS-data'), { type: 'application/octet-stream' });
	const blobUrl = h.URLMock.createObjectURL(psdBlob);
	const anchor = new h.FakeAnchor(blobUrl, '../assets/layered.psd');
	anchor.click();
	await flush();
	assert.equal(anchor.nativeClicks, 0);
	assert.equal(sent.some((m) => m.kind === 'save' && m.payload.filename === 'layered.psd'), true);

	// Remove background runs offline without alert when installed
	const bgResult = await h.window.GUI.modules['image/remove_background'].remove_background();
	assert.equal(bgResult, 'ran-bg');
	assert.equal(h.alerts.length, 0);

	// Quit prompt: discard -> true
	h.window.setDirty(true);
	const quitDiscard = await h.window.luciaPrepareForQuit();
	assert.equal(quitDiscard, true);

	// Quit prompt: cancel -> false
	h.window.setDirty(true);
	h.window.DocumentFile.file = { name: 'cancel.psd' };
	const quitCancel = await h.window.luciaPrepareForQuit();
	assert.equal(quitCancel, false);

	// Quit prompt: save -> saves & returns true
	h.window.setDirty(true);
	h.window.DocumentFile.file = { name: 'save.psd' };
	const quitSave = await h.window.luciaPrepareForQuit();
	assert.equal(quitSave, true);

	console.log('PASS: Windows WebView2 bridge protocol');
}

async function testWebKitGtkAndMac() {
	const savedCalls = [];
	const closeCalls = [];

	const h = createHarness({
		location: { protocol: 'lucia-app:', host: 'editor', origin: 'lucia-app://editor' },
		webkit: {
			messageHandlers: {
				luciaSaveDocument: {
					async postMessage(payload) {
						savedCalls.push(payload);
						return payload.filename;
					}
				},
				luciaChooseDocumentClose: {
					async postMessage(name) {
						closeCalls.push(name);
						return name === 'discard.png' ? 'discard' : name === 'cancel.png' ? 'cancel' : 'save';
					}
				}
			}
		},
		manifestResponse: null,
		dirty: false,
		file: { name: 'sprite.png' }
	});
	await flush();

	// Clean document quits without prompt
	assert.equal(await h.window.luciaPrepareForQuit(), true);
	assert.equal(closeCalls.length, 0);

	// Missing AI model shows clear Settings > Raster Studio message instead of running
	await h.window.GUI.modules['image/remove_background'].remove_background();
	assert.equal(h.window.GUI.modules['image/remove_background'].called, 0);
	assert.equal(h.alerts.length, 1);
	assert.match(h.alerts[0].msg, /Settings > Raster Studio/);

	// Unallowed extension is normalized to .png
	await h.window.miniPaint.on_save({ blob: new FakeBlob(Buffer.from('abc')), name: 'evil.exe' });
	assert.equal(savedCalls[0].filename, 'evil.png');

	// draw_test_rect inserts a real layer
	const drawRes = h.window.luciaDocumentCommand({ operation: 'draw_test_rect' });
	assert.equal(typeof drawRes, 'object');
	assert.equal(drawRes.ok, true);
	await flush();
	assert.equal(h.insertedLayers.length, 1);
	assert.equal(h.insertedLayers[0].name, 'Lucia Test Rect');

	console.log('PASS: Linux WebKitGTK / macOS WKWebView bridge protocol');
}

async function testDragPerformanceOptimizations() {
	let nextRafId = 0;
	const rafQueue = new Map();
	const runRaf = () => {
		const entries = [...rafQueue.entries()];
		rafQueue.clear();
		for (const [, cb] of entries) cb();
	};

	const drawCalls = [];
	let statusUpdates = 0;
	const selectMoves = [];
	let selectMouseupSawMove = null;
	const selectionMoves = [];
	let selectionMouseupSawMove = null;
	let baseIsDragging = false;

	const bodyClasses = new Set(['theme-light']);
	const selection = {
		view_matrix: { a: 1, b: 0, c: 0, d: 1, e: 0, f: 0 },
		preview: null,
		mask: null,
		draw(nowOnly) {
			drawCalls.push({ nowOnly, preview: this.preview });
		},
		set_preview(path, mode) {
			this.preview = path ? { path, mode: mode || 'replace' } : null;
			window.AppConfig.need_render = true;
		},
		update_move() {
			this.draw(true);
		},
		end_move() {
			this.draw(true);
			return true;
		},
		cancel_move() {
			this.draw(true);
		},
		get_bounds() {
			return this.mask ? { x: 1, y: 2, width: 3, height: 4 } : null;
		},
		set_mask(m) {
			this.mask = m;
		}
	};

	const statusBar = {
		pointer: null,
		set_pointer() {
			this.update_position();
		},
		update_position() {
			statusUpdates++;
		}
	};

	const selectTool = {
		marquee: null,
		moving: false,
		mousemove(e) {
			selectMoves.push({ pageX: e.pageX, pageY: e.pageY });
		},
		mouseup() {
			selectMouseupSawMove = selectMoves.length ? selectMoves[selectMoves.length - 1] : null;
			this.marquee = null;
		}
	};

	const selectionTool = {
		drag_from: null,
		moving: false,
		mousemove(e) {
			selectionMoves.push({ pageX: e.pageX, pageY: e.pageY });
			selection.set_preview({ x: e.pageX, y: e.pageY }, 'replace');
		},
		mouseup() {
			selectionMouseupSawMove = selectionMoves.length ? selectionMoves[selectionMoves.length - 1] : null;
			this.drag_from = null;
		}
	};

	const window = {
		location: { protocol: 'lucia-app:', host: 'editor', origin: 'lucia-app://editor' },
		requestAnimationFrame(cb) {
			const id = ++nextRafId;
			rafQueue.set(id, cb);
			return id;
		},
		cancelAnimationFrame(id) {
			rafQueue.delete(id);
		},
		fetch: async () => ({ ok: false, json: async () => ({}) }),
		AppConfig: { WIDTH: 640, HEIGHT: 480, layers: [{ id: 1 }], TOOL: { name: 'selection' }, need_render: false },
		Selection: selection,
		Layers: {
			Base_gui: {
				GUI_status_bar: statusBar,
				GUI_tools: {
					active_tool: 'selection',
					tools_modules: {
						select: { object: selectTool },
						selection: { object: selectionTool }
					}
				},
				modules: {}
			},
			Selection: selection,
			renderer: {
				is_dragging() { return baseIsDragging; }
			}
		},
		miniPaint: {
			ready: Promise.resolve(),
			on_save: null
		}
	};

	const document = {
		readyState: 'complete',
		cookie: '',
		title: 'miniPaint',
		body: {
			classList: {
				add: (...xs) => xs.forEach((x) => bodyClasses.add(x)),
				remove: (...xs) => xs.forEach((x) => bodyClasses.delete(x)),
				contains: (x) => bodyClasses.has(x)
			},
			get className() { return [...bodyClasses].join(' '); }
		},
		getElementById: () => null,
		addEventListener() {}
	};

	vm.runInNewContext(bridgeCode, {
		window,
		document,
		Blob: FakeBlob,
		FileReader: FakeFileReader,
		HTMLAnchorElement: FakeAnchor,
		URL: { createObjectURL: () => 'blob:x', revokeObjectURL: () => {} },
		Set, Map, Promise, Error, Object, Array, Number, Boolean, String, Math, JSON, Date, console,
		queueMicrotask,
		setTimeout, clearTimeout
	}, { filename: 'lucia-bridge.js' });
	await flush();

	// 1. Selection.set_preview with view_matrix does NOT set need_render and coalesces 50 calls into 1 draw(true).
	window.AppConfig.need_render = false;
	for (let i = 0; i < 50; i++) {
		selection.set_preview({ rect: i }, 'replace');
	}
	assert.equal(window.AppConfig.need_render, false, 'set_preview should not trigger full-layer need_render');
	assert.equal(drawCalls.length, 0, 'set_preview should defer draw to rAF');
	runRaf();
	assert.equal(drawCalls.length, 1, '50 set_preview calls should coalesce to 1 draw');
	assert.equal(drawCalls[0].nowOnly, true);
	assert.equal(drawCalls[0].preview.path.rect, 49);

	// 2. Selection.update_move coalesces 50 calls into 1 draw(true) on rAF.
	drawCalls.length = 0;
	for (let i = 0; i < 50; i++) {
		selection.update_move({ x: i, y: i }, false);
	}
	assert.equal(drawCalls.length, 0);
	runRaf();
	assert.equal(drawCalls.length, 1);
	assert.equal(drawCalls[0].nowOnly, true);

	// 3. GUI_status_bar.set_pointer coalesces 50 pointermoves into 1 update_position on rAF.
	for (let i = 0; i < 50; i++) {
		statusBar.set_pointer({ target: { id: 'canvas_minipaint' }, pointerType: 'mouse', pageX: 10.9 + i, pageY: 20.8 + i });
	}
	assert.equal(statusBar.pointer.x, 59);
	assert.equal(statusBar.pointer.y, 69);
	assert.equal(statusUpdates, 0);
	runRaf();
	assert.equal(statusUpdates, 1);

	// 4. Selection tool drag sets renderer.is_dragging() === true, coalesces moves, flushes draw in same rAF frame.
	assert.equal(window.Layers.renderer.is_dragging(), false);
	drawCalls.length = 0;
	selectionTool.drag_from = { x: 0, y: 0 };
	assert.equal(window.Layers.renderer.is_dragging(), true);
	for (let i = 1; i <= 50; i++) {
		selectionTool.mousemove({ type: 'mousemove', target: { id: 'canvas_minipaint' }, pageX: i, pageY: i * 2 });
	}
	assert.equal(selectionMoves.length, 0);
	assert.equal(drawCalls.length, 0);
	runRaf();
	assert.equal(selectionMoves.length, 1);
	assert.equal(selectionMoves[0].pageX, 50);
	assert.equal(drawCalls.length, 1, 'selection draw should flush in the same rAF frame');
	selectionTool.mousemove({ type: 'mousemove', target: { id: 'canvas_minipaint' }, pageX: 99, pageY: 198 });
	selectionTool.mouseup({ type: 'mouseup', target: { id: 'canvas_minipaint' }, pageX: 99, pageY: 198 });
	assert.equal(selectionMouseupSawMove.pageX, 99, 'mouseup must flush final coalesced move');
	assert.equal(window.Layers.renderer.is_dragging(), false);

	// 5. Select tool marquee drag sets renderer.is_dragging() === true, coalesces moves, flushes before mouseup.
	selectTool.marquee = { x: 0, y: 0, active: true };
	assert.equal(window.Layers.renderer.is_dragging(), true);
	for (let i = 1; i <= 50; i++) {
		selectTool.mousemove({ type: 'mousemove', target: { id: 'canvas_minipaint' }, pageX: i * 3, pageY: i });
	}
	assert.equal(selectMoves.length, 0);
	selectTool.mouseup({ type: 'mouseup', target: { id: 'canvas_minipaint' }, pageX: 150, pageY: 50 });
	assert.equal(selectMoves.length, 1);
	assert.equal(selectMouseupSawMove.pageX, 150);
	assert.equal(window.Layers.renderer.is_dragging(), false);

	// 6. Base renderer.is_dragging() === true is preserved.
	baseIsDragging = true;
	assert.equal(window.Layers.renderer.is_dragging(), true);

	console.log('PASS: Selection and marquee drag performance optimizations');
}

await testWebView2Windows();
await testWebKitGtkAndMac();
await testDragPerformanceOptimizations();
console.log('ALL RASTER STUDIO BRIDGE PROTOCOL TESTS PASSED');
