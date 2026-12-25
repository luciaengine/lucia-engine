/*
 * Lucia Editor WebView bridge for the embedded Paint Studio workspace.
 * Built on MIT-licensed Klecks; supports macOS WKWebView, Linux WebKitGTK,
 * and Windows WebView2 using Lucia's shared bundled web app protocol.
 */
(function () {
	'use strict';

	var ALLOWED_EXTENSIONS = new Set([
		'.png', '.psd', '.jpg', '.jpeg', '.webp'
	]);

	// Default Paint Studio to dark mode on first launch to match Lucia Editor.
	try {
		if (!window.localStorage.getItem('klecks-theme')) {
			window.localStorage.setItem('klecks-theme', 'dark');
		}
		if (window.localStorage.getItem('klecks-theme') === 'dark') {
			document.documentElement.classList.add('kl-theme-dark');
		}
	} catch (e) {
		document.documentElement.classList.add('kl-theme-dark');
	}

	// Custom lucia-app:// scheme does not support Service Workers.
	try {
		if (window.location.protocol === 'lucia-app:' && navigator && 'serviceWorker' in navigator) {
			Object.defineProperty(navigator, 'serviceWorker', {
				configurable: true,
				value: {
					register: function () { return Promise.resolve(null); },
					ready: Promise.resolve(null),
					getRegistrations: function () { return Promise.resolve([]); },
					addEventListener: function () {},
					removeEventListener: function () {}
				}
			});
		}
	} catch (e) {
		// Ignore if navigator.serviceWorker is non-configurable.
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
		var base = String(name || 'painting.png').split(/[\\/]/).pop() || 'painting.png';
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

	function dataUrlToBase64(url) {
		var comma = String(url || '').indexOf(',');
		return comma >= 0 ? url.slice(comma + 1) : '';
	}

	async function savePayloadThroughLucia(base64, name) {
		var bridge = getSaveBridge();
		if (!bridge) {
			throw new Error('Lucia save bridge is unavailable.');
		}
		var filename = sanitizeFilename(name);
		return bridge.postMessage({ filename: filename, contents: base64 });
	}

	var objectUrlBlobs = new Map();
	if (typeof URL !== 'undefined' && typeof URL.createObjectURL === 'function') {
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
	}

	if (typeof HTMLAnchorElement !== 'undefined' && HTMLAnchorElement.prototype) {
		var nativeAnchorClick = HTMLAnchorElement.prototype.click;
		HTMLAnchorElement.prototype.click = function () {
			var bridge = getSaveBridge();
			var download = this.getAttribute('download');
			var href = this.getAttribute('href') || this.href || '';
			if (bridge && download) {
				if (href.indexOf('blob:') === 0) {
					var blob = objectUrlBlobs.get(href);
					if (blob) {
						blobToBase64(blob).then(function (b64) {
							return savePayloadThroughLucia(b64, download);
						}).catch(function (err) {
							console.error('Paint Studio save failed:', err);
						});
						return;
					}
				} else if (href.indexOf('data:') === 0) {
					var b64 = dataUrlToBase64(href);
					if (b64) {
						savePayloadThroughLucia(b64, download).catch(function (err) {
							console.error('Paint Studio save failed:', err);
						});
						return;
					}
				}
			}
			return nativeAnchorClick.apply(this, arguments);
		};
	}

	window.luciaPrepareForQuit = async function () {
		void getClosePromptBridge();
		return true;
	};

	window.luciaDocumentCommand = function (request) {
		var op = request && request.operation;
		if (op === 'inspect') {
			var loading = document.getElementById('loading-screen');
			var canvases = document.querySelectorAll('canvas').length;
			return {
				documentId: 'paint-studio-active',
				ready: !loading && canvases > 0,
				title: document.title,
				hasSaveBridge: Boolean(getSaveBridge()),
				canvasCount: canvases,
				darkMode: document.documentElement.classList.contains('kl-theme-dark')
			};
		}
		return { error: 'Unsupported command: ' + String(op || '') };
	};
})();
