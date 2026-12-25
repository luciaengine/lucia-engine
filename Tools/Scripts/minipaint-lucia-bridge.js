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
		var saved = await bridge.postMessage({ filename: filename, contents: contents });
		return saved;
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

	function hasUnsavedDocumentChanges() {
		if (!window.State || !window.State.action_history || window.State.action_history_index <= 0) {
			return false;
		}
		if (window.DocumentFile && typeof window.DocumentFile.has_unsaved_changes === 'function') {
			if (window.DocumentFile.file != null) {
				return Boolean(window.DocumentFile.has_unsaved_changes());
			}
			// Untitled document: only treat as dirty if at least one non-selection edit exists.
			if (typeof window.DocumentFile.get_last_change === 'function') {
				return window.DocumentFile.get_last_change() != null;
			}
		}
		return false;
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
			var layers = Array.isArray(cfg.layers) ? cfg.layers : [];
			var activeTool = (window.GUI && window.GUI.GUI_tools && window.GUI.GUI_tools.active_tool)
				? window.GUI.GUI_tools.active_tool
				: (cfg.TOOL && cfg.TOOL.name) || '';
			return JSON.stringify({
				ready: Boolean(window.AppConfig && window.Layers),
				title: document.title,
				width: Number(cfg.WIDTH || 0),
				height: Number(cfg.HEIGHT || 0),
				layerCount: layers.length,
				activeTool: String(activeTool || ''),
				dirty: hasUnsavedDocumentChanges(),
				hasSaveBridge: Boolean(getSaveBridge()),
				theme: document.body ? document.body.className : ''
			});
		}
		return JSON.stringify({ error: 'Unsupported command: ' + String(op || '') });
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
			}).catch(function () {});
		}
	}

	if (document.readyState === 'loading') {
		document.addEventListener('DOMContentLoaded', attachEmbedHooks);
	} else {
		attachEmbedHooks();
	}
})();
