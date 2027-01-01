// Only the standalone static site registers this worker, on explicit request.
// No project files, cross-origin requests, API responses or session URLs.
const base = self.registration.scope;
const store = 'lucia-static-v1:' + base;
self.addEventListener('install', event => event.waitUntil(self.skipWaiting()));
self.addEventListener('activate', event => event.waitUntil(self.clients.claim()));
self.addEventListener('fetch', event => {
    const request = event.request;
    if (request.method !== 'GET' || !request.url.startsWith(base)) return;
    const url = new URL(request.url);
    const relative = url.pathname.slice(new URL(base).pathname.length);
    if (request.mode === 'navigate' && (relative === '' || relative === 'index.html')) {
        event.respondWith(fetch(request).catch(async () => {
            const saved = await (await caches.open(store)).match(base + 'index.html');
            return saved || Response.error();
        }));
    } else if (!url.search && (relative === 'lucia-editor-logo.webp' || /^managed-[a-f0-9]{12}\//.test(relative))) {
        event.respondWith((async () => {
            const cache = await caches.open(store);
            const saved = await cache.match(request);
            if (saved) return saved;
            return fetch(request);
        })());
    }
});
