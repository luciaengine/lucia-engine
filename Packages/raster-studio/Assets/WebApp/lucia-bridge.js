/*
 * Lucia Editor WebView bridge for the embedded Raster Studio (miniPaint) workspace.
 * Supports macOS WKWebView, Linux WebKitGTK, and Windows WebView2 using the same
 * message protocol as OpenPencil (Tools/Scripts/openpencil-desktop-bridge.patch).
 */
(function () {
	'use strict';

	var ALLOWED_EXTENSIONS = new Set([
		'.png', '.jpg', '.jpeg', '.webp', '.psd', '.gif', '.bmp', '.json'
	]);

	var aiManifest = {
		runtimeInstalled: false,
		background: null,
		inpaint: null
	};
	var lastQuitResult = { done: false, approved: null };
	var flushPendingSelectionDraw = null;

	function getGui() {
		return window.GUI || (window.Layers && window.Layers.Base_gui) || null;
	}

	function requestFrame(cb) {
		var fn = (typeof window.requestAnimationFrame === 'function')
			? window.requestAnimationFrame
			: (typeof requestAnimationFrame === 'function' ? requestAnimationFrame : null);
		if (fn) {
			return fn.call(window, cb);
		}
		return setTimeout(cb, 16);
	}

	function cancelFrame(id) {
		var fn = (typeof window.cancelAnimationFrame === 'function')
			? window.cancelAnimationFrame
			: (typeof cancelAnimationFrame === 'function' ? cancelAnimationFrame : null);
		if (fn) {
			return fn.call(window, id);
		}
		return clearTimeout(id);
	}

	function snapshotMouseEvent(e) {
		if (!e) {
			return e;
		}
		return {
			type: e.type,
			target: e.target,
			pageX: e.pageX,
			pageY: e.pageY,
			clientX: e.clientX,
			clientY: e.clientY,
			shiftKey: Boolean(e.shiftKey),
			altKey: Boolean(e.altKey),
			ctrlKey: Boolean(e.ctrlKey),
			metaKey: Boolean(e.metaKey),
			button: e.button,
			buttons: e.buttons,
			pointerType: e.pointerType,
			isPrimary: e.isPrimary
		};
	}

	function coalesceToolMouseDrag(tool, isActiveDrag) {
		if (!tool || tool.__luciaDragCoalesced || typeof tool.mousemove !== 'function' || typeof tool.mouseup !== 'function') {
			return;
		}
		tool.__luciaDragCoalesced = true;
		var origMousemove = tool.mousemove;
		var origMouseup = tool.mouseup;
		var pendingEvent = null;
		var rafId = null;

		function flushPending() {
			if (rafId !== null) {
				cancelFrame(rafId);
				rafId = null;
			}
			if (pendingEvent !== null) {
				var ev = pendingEvent;
				pendingEvent = null;
				origMousemove.call(tool, ev);
				if (flushPendingSelectionDraw) {
					flushPendingSelectionDraw();
				}
			}
		}

		tool.mousemove = function (e) {
			if (!isActiveDrag.call(this)) {
				flushPending();
				return origMousemove.call(this, e);
			}
			pendingEvent = snapshotMouseEvent(e);
			if (rafId === null) {
				rafId = requestFrame(function () {
					rafId = null;
					if (pendingEvent !== null) {
						var ev = pendingEvent;
						pendingEvent = null;
						origMousemove.call(tool, ev);
						if (flushPendingSelectionDraw) {
							flushPendingSelectionDraw();
						}
					}
				});
			}
		};

		tool.mouseup = function (e) {
			flushPending();
			return origMouseup.call(this, e);
		};
	}

	function installDragPerformanceOptimizations() {
		if (window.__luciaDragPerfInstalled) {
			return;
		}
		var gui = getGui();
		var selection = window.Selection || (window.Layers && window.Layers.Selection);
		var statusBar = gui && gui.GUI_status_bar;
		var toolsModules = gui && gui.GUI_tools && gui.GUI_tools.tools_modules;
		var selectionTool = toolsModules && toolsModules.selection && toolsModules.selection.object;
		var selectTool = toolsModules && toolsModules.select && toolsModules.select.object;
		var renderer = window.Layers && window.Layers.renderer;

		if (!selection && !statusBar && !selectionTool && !selectTool && !renderer) {
			return;
		}
		window.__luciaDragPerfInstalled = true;

		if (selection && !selection.__luciaFastPreview && typeof selection.draw === 'function') {
			selection.__luciaFastPreview = true;
			var origDraw = selection.draw;
			var drawRafId = null;
			var pendingNowOnly = true;

			function cancelScheduledDraw() {
				if (drawRafId !== null) {
					cancelFrame(drawRafId);
					drawRafId = null;
				}
				pendingNowOnly = true;
			}

			function runScheduledDraw() {
				if (drawRafId !== null) {
					cancelFrame(drawRafId);
					drawRafId = null;
				}
				var nowOnly = pendingNowOnly;
				pendingNowOnly = true;
				origDraw.call(selection, nowOnly);
			}

			function scheduleSelectionDraw(nowOnly) {
				pendingNowOnly = pendingNowOnly && (nowOnly !== false);
				if (drawRafId === null) {
					drawRafId = requestFrame(function () {
						drawRafId = null;
						var flag = pendingNowOnly;
						pendingNowOnly = true;
						origDraw.call(selection, flag);
					});
				}
			}

			flushPendingSelectionDraw = function () {
				if (drawRafId !== null) {
					runScheduledDraw();
				}
			};

			if (typeof selection.set_preview === 'function') {
				selection.set_preview = function (path, mode) {
					this.preview = path ? { path: path, mode: mode || 'replace' } : null;
					if (this.view_matrix != null) {
						scheduleSelectionDraw(true);
					} else if (window.AppConfig) {
						window.AppConfig.need_render = true;
					}
				};
			}

			if (typeof selection.update_move === 'function') {
				var origUpdateMove = selection.update_move;
				selection.update_move = function () {
					var prevDraw = this.draw;
					this.draw = scheduleSelectionDraw;
					try {
						return origUpdateMove.apply(this, arguments);
					} finally {
						this.draw = prevDraw;
					}
				};
			}

			if (typeof selection.end_move === 'function') {
				var origEndMove = selection.end_move;
				selection.end_move = function () {
					cancelScheduledDraw();
					return origEndMove.apply(this, arguments);
				};
			}

			if (typeof selection.cancel_move === 'function') {
				var origCancelMove = selection.cancel_move;
				selection.cancel_move = function () {
					cancelScheduledDraw();
					return origCancelMove.apply(this, arguments);
				};
			}
		}

		if (statusBar && !statusBar.__luciaCoalescedPointer && typeof statusBar.set_pointer === 'function') {
			statusBar.__luciaCoalescedPointer = true;
			var statusRafId = null;
			statusBar.set_pointer = function (event) {
				this.pointer = null;
				if (event && event.target && event.target.id === 'canvas_minipaint') {
					var isMouse = event.pointerType === 'mouse';
					this.pointer = {
						x: isMouse ? Math.floor(event.pageX) : event.pageX,
						y: isMouse ? Math.floor(event.pageY) : event.pageY
					};
				}
				if (statusRafId === null) {
					var self = this;
					statusRafId = requestFrame(function () {
						statusRafId = null;
						if (typeof self.update_position === 'function') {
							self.update_position();
						}
					});
				}
			};
		}

		if (selectionTool) {
			coalesceToolMouseDrag(selectionTool, function () {
				return this.drag_from != null || this.moving;
			});
		}

		if (selectTool) {
			coalesceToolMouseDrag(selectTool, function () {
				return this.marquee != null || this.moving;
			});
		}

		if (renderer && !renderer.__luciaDragStatePatched && typeof renderer.is_dragging === 'function') {
			renderer.__luciaDragStatePatched = true;
			var origIsDragging = renderer.is_dragging;
			renderer.is_dragging = function () {
				if (origIsDragging.apply(this, arguments)) {
					return true;
				}
				if (selectTool && selectTool.marquee != null) {
					return true;
				}
				if (selectionTool && (selectionTool.drag_from != null || selectionTool.moving)) {
					return true;
				}
				return false;
			};
		}
	}

	function benchmarkSelectionDrag() {
		installDragPerformanceOptimizations();
		var gui = getGui();
		var layers = window.Layers;
		var selection = window.Selection || (layers && layers.Selection);
		var cfg = window.AppConfig;
		var toolsModules = gui && gui.GUI_tools && gui.GUI_tools.tools_modules;
		var selectionTool = toolsModules && toolsModules.selection && toolsModules.selection.object;
		if (!layers || !selection || !cfg || !selectionTool) {
			return { error: 'Selection tool is not initialized yet.' };
		}

		var canvas = document.getElementById('canvas_minipaint');
		var rect = (canvas && typeof canvas.getBoundingClientRect === 'function')
			? canvas.getBoundingClientRect()
			: { left: 200, top: 100, width: 320, height: 240 };

		var prevTool = cfg.TOOL;
		var prevMask = selection.mask;
		var prevNeedRender = cfg.need_render;
		var prevMouse = cfg.mouse ? Object.assign({}, cfg.mouse) : cfg.mouse;
		var origRenderMain = layers.render_main;
		var fullLayerRenders = 0;
		var needRenderSetDuringDrag = false;
		var origBaseSelIsDrag = selectionTool.Base_selection ? selectionTool.Base_selection.is_drag : false;
		var hadStateHistory = Boolean(window.State && Array.isArray(window.State.action_history));
		var prevHistoryLen = hadStateHistory ? window.State.action_history.length : 0;
		var prevHistoryIdx = hadStateHistory ? window.State.action_history_index : 0;

		if (typeof origRenderMain === 'function') {
			layers.render_main = function () {
				fullLayerRenders++;
				return origRenderMain.apply(this, arguments);
			};
		}

		var canvasOffset = (gui && gui.canvas_offset)
			? gui.canvas_offset
			: { x: rect.left, y: rect.top };

		function toWorldMouse(pageX, pageY, clickX, clickY, isDrag) {
			var lx = pageX - canvasOffset.x;
			var ly = pageY - canvasOffset.y;
			var world = (typeof layers.get_world_coords === 'function')
				? layers.get_world_coords(lx, ly)
				: { x: lx, y: ly };
			var origin = (typeof layers.get_world_coords === 'function')
				? layers.get_world_coords(0, 0)
				: { x: 0, y: 0 };
			return {
				x: world.x,
				y: world.y,
				x_rel: world.x - origin.x,
				y_rel: world.y - origin.y,
				click_x: clickX,
				click_y: clickY,
				last_click_x: clickX,
				last_click_y: clickY,
				last_x: world.x,
				last_y: world.y,
				valid: true,
				click_valid: true,
				is_drag: isDrag,
				speed_average: 0
			};
		}

		var startX = Math.round(rect.left + Math.min(40, rect.width * 0.15));
		var startY = Math.round(rect.top + Math.min(40, rect.height * 0.15));
		var steps = 120;
		var endX = Math.round(rect.left + Math.min(rect.width - 20, Math.max(180, rect.width * 0.75)));
		var endY = Math.round(rect.top + Math.min(rect.height - 20, Math.max(140, rect.height * 0.75)));
		var clickWorld = toWorldMouse(startX, startY, 0, 0, true);

		function makeEvent(type, x, y, buttons) {
			return {
				type: type,
				target: canvas,
				pageX: x,
				pageY: y,
				clientX: x,
				clientY: y,
				shiftKey: false,
				altKey: false,
				ctrlKey: false,
				metaKey: false,
				button: 0,
				buttons: buttons,
				pointerType: 'mouse',
				isPrimary: true
			};
		}

		var previewWasActive = false;
		var dragDuringFlag = false;
		var selectionBounds = null;
		var startMs = (typeof performance !== 'undefined' && performance.now) ? performance.now() : Date.now();
		try {
			cfg.TOOL = { name: 'selection' };
			cfg.need_render = false;
			if (selectionTool.Base_selection) {
				selectionTool.Base_selection.is_drag = true;
			}
			cfg.mouse = toWorldMouse(startX, startY, clickWorld.x, clickWorld.y, true);
			selectionTool.mousedown(makeEvent('mousedown', startX, startY, 1));
			dragDuringFlag = Boolean(layers.renderer && layers.renderer.is_dragging && layers.renderer.is_dragging());

			for (var i = 1; i <= steps; i++) {
				var t = i / steps;
				var x = Math.round(startX + (endX - startX) * t);
				var y = Math.round(startY + (endY - startY) * t);
				cfg.mouse = toWorldMouse(x, y, clickWorld.x, clickWorld.y, true);
				selectionTool.mousemove(makeEvent('mousemove', x, y, 1));
				if (cfg.need_render) {
					needRenderSetDuringDrag = true;
				}
			}
			cfg.mouse = toWorldMouse(endX, endY, clickWorld.x, clickWorld.y, false);
			if (typeof selectionTool.drag_from === 'object' && selectionTool.drag_from !== null) {
				// Trigger flush via mouseup which flushes latest coalesced move first.
				selectionTool.mouseup(makeEvent('mouseup', endX, endY, 0));
			}
			previewWasActive = selection.mask != null || selection.preview != null;
			selectionBounds = typeof selection.get_bounds === 'function' ? selection.get_bounds() : null;
		} finally {
			var elapsedMs = ((typeof performance !== 'undefined' && performance.now) ? performance.now() : Date.now()) - startMs;
			if (typeof origRenderMain === 'function') {
				layers.render_main = origRenderMain;
			}
			if (selectionTool.Base_selection) {
				selectionTool.Base_selection.is_drag = origBaseSelIsDrag;
			}
			selection.set_mask(prevMask);
			selection.preview = null;
			if (typeof selection.draw === 'function') {
				selection.draw(true);
			}
			if (hadStateHistory) {
				window.State.action_history.length = prevHistoryLen;
				window.State.action_history_index = prevHistoryIdx;
			}
			cfg.mouse = prevMouse;
			cfg.TOOL = prevTool;
			cfg.need_render = prevNeedRender;
		}

		return {
			ok: true,
			moveSteps: steps,
			elapsedMs: Number(elapsedMs.toFixed(3)),
			fullLayerRendersDuringDrag: fullLayerRenders,
			needRenderSetDuringDrag: needRenderSetDuringDrag,
			isDraggingDuringDrag: dragDuringFlag,
			previewWasActive: previewWasActive,
			selectionBounds: selectionBounds
		};
	}

	function luciaWebKit() {
		if (window.location.protocol !== 'lucia-app:' || window.location.host !== 'editor') {
			return undefined;
		}
		return window.webkit && window.webkit.messageHandlers;
	}

	function luciaWebView2() {
		if (window.location.origin !== 'https://lucia-editor.invalid') {
			return undefined;
		}
		return window.chrome && window.chrome.webview;
	}

	var nextMessageId = 0;
	function sendWebView2(host, kind, payload) {
		var id = ++nextMessageId;
		return new Promise(function (resolve, reject) {
			function receive(event) {
				if (!event.data || event.data.id !== id) {
					return;
				}
				host.removeEventListener('message', receive);
				if (event.data.error) {
					reject(new Error(event.data.error));
				} else {
					resolve(event.data.value);
				}
			}
			host.addEventListener('message', receive);
			try {
				host.postMessage({ id: id, kind: kind, payload: payload });
			} catch (error) {
				host.removeEventListener('message', receive);
				reject(error);
			}
		});
	}

	function getSaveBridge() {
		var wv2 = luciaWebView2();
		if (wv2) {
			return {
				postMessage: function (data) {
					return sendWebView2(wv2, 'save', data);
				}
			};
		}
		var wk = luciaWebKit();
		return wk && wk.luciaSaveDocument;
	}

	function getClosePromptBridge() {
		var wv2 = luciaWebView2();
		if (wv2) {
			return function (name) {
				return sendWebView2(wv2, 'confirm', name);
			};
		}
		var wk = luciaWebKit();
		if (wk && wk.luciaChooseDocumentClose) {
			return function (name) {
				return wk.luciaChooseDocumentClose.postMessage(name);
			};
		}
		return undefined;
	}

	function hasAllowedExtension(filename) {
		if (!filename) {
			return false;
		}
		var dot = filename.lastIndexOf('.');
		if (dot < 0) {
			return false;
		}
		return ALLOWED_EXTENSIONS.has(filename.slice(dot).toLowerCase());
	}

	function sanitizeFilename(name) {
		var base = String(name || 'image.png').split(/[\\/]/).pop() || 'image.png';
		if (!hasAllowedExtension(base)) {
			base = base.replace(/\.[^.]*$/, '') + '.png';
		}
		return base;
	}

	function blobToBase64(blob) {
		return new Promise(function (resolve, reject) {
			var reader = new FileReader();
			reader.onload = function () {
				var result = String(reader.result || '');
				var comma = result.indexOf(',');
				resolve(comma >= 0 ? result.slice(comma + 1) : result);
			};
			reader.onerror = function () {
				reject(reader.error || new Error('Failed to encode image bytes.'));
			};
			reader.readAsDataURL(blob);
		});
	}

	async function saveBlobThroughLucia(blob, name) {
		var bridge = getSaveBridge();
		if (!bridge) {
			throw new Error('Lucia save bridge is unavailable.');
		}
		var filename = sanitizeFilename(name);
		var contents = await blobToBase64(blob);
		return bridge.postMessage({ filename: filename, contents: contents });
	}

	async function refreshAiModels() {
		if (typeof window.fetch !== 'function') {
			return aiManifest;
		}
		try {
			var response = await window.fetch('models/ai-models.json', { cache: 'no-store' });
			if (!response || !response.ok) {
				return aiManifest;
			}
			var data = await response.json();
			if (data && typeof data === 'object') {
				aiManifest = {
					runtimeInstalled: Boolean(data.runtimeInstalled),
					background: data.background && data.background.url ? data.background : null,
					inpaint: data.inpaint && data.inpaint.url ? data.inpaint : null
				};
				if (window.AppConfig) {
					var nextModels = Object.assign({}, window.AppConfig.ai_models || {});
					if (aiManifest.background) {
						nextModels.background = Object.assign({}, aiManifest.background, { host: null });
					}
					if (aiManifest.inpaint) {
						nextModels.inpaint = Object.assign({}, aiManifest.inpaint, { host: null });
					}
					window.AppConfig.ai_models = nextModels;
				}
			}
		} catch (e) {
			// Offline or no models manifest yet.
		}
		return aiManifest;
	}

	function notifyInstallBackgroundModel() {
		var msg = 'AI Background Removal model is not installed yet.\n'
			+ 'Open Settings > Raster Studio and click "Install Background Removal (Hugging Face)" once to download it for offline use.';
		if (window.alertify && typeof window.alertify.alert === 'function') {
			window.alertify.alert('Background Removal', msg);
		} else {
			console.warn(msg);
		}
	}

	function wrapAiMenuActions() {
		var gui = getGui();
		if (!gui || !gui.modules) {
			return;
		}
		var bgMod = gui.modules['image/remove_background'];
		if (!bgMod || bgMod.__luciaWrapped) {
			return;
		}
		bgMod.__luciaWrapped = true;
		['remove_background', 'select_subject'].forEach(function (method) {
			if (typeof bgMod[method] !== 'function') {
				return;
			}
			var original = bgMod[method].bind(bgMod);
			bgMod[method] = async function () {
				var args = Array.prototype.slice.call(arguments);
				await refreshAiModels();
				if (!aiManifest.runtimeInstalled || !aiManifest.background) {
					notifyInstallBackgroundModel();
					return;
				}
				return original.apply(null, args);
			};
		});
	}

	// Ensure dark theme cookie is defaulted before first init if the user has not chosen one.
	try {
		if (!/(?:^|;\s*)theme=/.test(document.cookie)) {
			document.cookie = 'theme=dark; path=/; SameSite=Lax';
		}
		if (document.body && !document.body.classList.contains('theme-dark')) {
			document.body.classList.remove('theme-light', 'theme-grey', 'theme-green');
			document.body.classList.add('theme-dark');
		}
	} catch (e) {
		// Ignore restricted cookie contexts.
	}

	// Intercept blob object URLs so FileSaver (Save As / Export / GIF / JSON / PSD) routes through Lucia.
	var objectUrlBlobs = new Map();
	var nativeCreateObjectURL = URL.createObjectURL.bind(URL);
	var nativeRevokeObjectURL = URL.revokeObjectURL.bind(URL);

	URL.createObjectURL = function (obj) {
		var url = nativeCreateObjectURL(obj);
		if (obj instanceof Blob) {
			objectUrlBlobs.set(url, obj);
		}
		return url;
	};

	URL.revokeObjectURL = function (url) {
		objectUrlBlobs.delete(url);
		return nativeRevokeObjectURL(url);
	};

	if (typeof HTMLAnchorElement !== 'undefined' && HTMLAnchorElement.prototype) {
		var nativeAnchorClick = HTMLAnchorElement.prototype.click;
		HTMLAnchorElement.prototype.click = function () {
			var bridge = getSaveBridge();
			var download = this.getAttribute('download');
			var href = this.getAttribute('href') || this.href || '';
			if (bridge && download && href.indexOf('blob:') === 0) {
				var blob = objectUrlBlobs.get(href);
				if (blob) {
					var targetName = sanitizeFilename(download);
					saveBlobThroughLucia(blob, targetName).then(function (savedName) {
						if (savedName && window.DocumentFile) {
							try {
								window.DocumentFile.mark_saved(window.DocumentFile.file);
							} catch (e) {
								// Ignore if no active DocumentFile handle.
							}
						}
					}).catch(function (err) {
						console.error('Raster Studio save failed:', err);
					});
					return;
				}
			}
			return nativeAnchorClick.apply(this, arguments);
		};
	}

	function hasUnsavedDocumentChanges() {
		if (!window.State || !window.State.action_history || window.State.action_history_index <= 0) {
			return false;
		}
		if (window.DocumentFile && typeof window.DocumentFile.has_unsaved_changes === 'function') {
			if (window.DocumentFile.file != null) {
				return Boolean(window.DocumentFile.has_unsaved_changes());
			}
			if (typeof window.DocumentFile.get_last_change === 'function') {
				return window.DocumentFile.get_last_change() != null;
			}
		}
		return false;
	}

	function drawTestRect() {
		if (!window.Layers || !window.AppConfig || !window.State) {
			return { error: 'Editor is not initialized yet.' };
		}
		var canvas = document.createElement('canvas');
		canvas.width = 128;
		canvas.height = 128;
		var ctx = canvas.getContext('2d');
		ctx.fillStyle = '#007ACC';
		ctx.fillRect(0, 0, canvas.width, canvas.height);
		ctx.fillStyle = '#F3C66E';
		ctx.fillRect(16, 16, 96, 96);

		if (typeof window.Layers.insert === 'function') {
			Promise.resolve(window.Layers.insert({
				name: 'Lucia Test Rect',
				type: 'image',
				x: 48,
				y: 48,
				width: canvas.width,
				height: canvas.height,
				width_original: canvas.width,
				height_original: canvas.height,
				data: canvas.toDataURL('image/png')
			})).catch(function (err) {
				console.error('draw_test_rect failed:', err);
			});
			return { ok: true, started: true };
		}
		return { error: 'Layers.insert is unavailable.' };
	}

	window.luciaPrepareForQuit = async function () {
		if (!hasUnsavedDocumentChanges()) {
			return true;
		}
		var prompt = getClosePromptBridge();
		if (!prompt) {
			return true;
		}
		var filename = (window.DocumentFile && window.DocumentFile.file && window.DocumentFile.file.name)
			? window.DocumentFile.file.name
			: 'Untitled.png';
		var choice = await prompt(filename);
		if (choice === 'discard') {
			return true;
		}
		if (choice === 'save' && window.miniPaint && typeof window.miniPaint.save === 'function') {
			try {
				await window.miniPaint.save();
				return !hasUnsavedDocumentChanges();
			} catch (e) {
				return false;
			}
		}
		return false;
	};

	window.luciaDocumentCommand = function (request) {
		var op = request && request.operation;
		if (op === 'inspect') {
			var cfg = window.AppConfig || {};
			var gui = getGui();
			var layers = Array.isArray(cfg.layers) ? cfg.layers : [];
			var activeTool = (gui && gui.GUI_tools && gui.GUI_tools.active_tool)
				? gui.GUI_tools.active_tool
				: (cfg.TOOL && cfg.TOOL.name) || '';
			return {
				documentId: 'raster-studio-active',
				ready: Boolean(window.AppConfig && window.Layers),
				title: document.title,
				width: Number(cfg.WIDTH || 0),
				height: Number(cfg.HEIGHT || 0),
				layerCount: layers.length,
				activeTool: String(activeTool || ''),
				dirty: hasUnsavedDocumentChanges(),
				hasSaveBridge: Boolean(getSaveBridge()),
				dragPerfInstalled: Boolean(window.__luciaDragPerfInstalled),
				aiRuntimeInstalled: Boolean(aiManifest.runtimeInstalled),
				aiBackgroundInstalled: Boolean(aiManifest.background),
				aiInpaintInstalled: Boolean(aiManifest.inpaint),
				theme: document.body ? document.body.className : ''
			};
		}
		if (op === 'draw_test_rect') {
			return drawTestRect();
		}
		if (op === 'trigger_save') {
			if (!window.miniPaint || typeof window.miniPaint.save !== 'function') {
				return { error: 'miniPaint.save is unavailable.' };
			}
			Promise.resolve().then(function () {
				return window.miniPaint.save();
			}).catch(function () {});
			return { ok: true, started: true };
		}
		if (op === 'trigger_quit_check') {
			lastQuitResult = { done: false, approved: null };
			Promise.resolve().then(function () {
				return window.luciaPrepareForQuit();
			}).then(function (approved) {
				lastQuitResult = { done: true, approved: Boolean(approved) };
			}, function () {
				lastQuitResult = { done: true, approved: false };
			});
			return { ok: true, started: true };
		}
		if (op === 'get_last_quit_result') {
			return { done: Boolean(lastQuitResult.done), approved: lastQuitResult.approved };
		}
		if (op === 'refresh_ai_models') {
			refreshAiModels();
			return { ok: true, started: true };
		}
		if (op === 'benchmark_selection_drag') {
			return benchmarkSelectionDrag();
		}
		return { error: 'Unsupported command: ' + String(op || '') };
	};

	window.__luciaRasterStudioBridge = {
		refreshAiModels: refreshAiModels,
		getAiManifest: function () { return aiManifest; }
	};

	function attachEmbedHooks() {
		if (!window.miniPaint) {
			return;
		}
		window.miniPaint.on_save = async function (payload) {
			if (!getSaveBridge()) {
				throw new Error('Lucia save bridge is unavailable.');
			}
			var saved = await saveBlobThroughLucia(payload.blob, payload.name || 'image.png');
			if (saved === null) {
				throw new Error('Save cancelled.');
			}
			return saved;
		};
		if (window.miniPaint.ready && typeof window.miniPaint.ready.then === 'function') {
			window.miniPaint.ready.then(function () {
				if (document.body) {
					document.body.classList.remove('theme-light', 'theme-grey', 'theme-green');
					document.body.classList.add('theme-dark');
				}
				if (window.DocumentFile) {
					window.DocumentFile.default_title = 'Raster Studio';
					document.title = 'Raster Studio';
				}
				wrapAiMenuActions();
				installDragPerformanceOptimizations();
				refreshAiModels();
			}).catch(function () {});
		}
	}

	if (document.readyState === 'loading') {
		document.addEventListener('DOMContentLoaded', attachEmbedHooks);
	} else {
		attachEmbedHooks();
	}
})();
