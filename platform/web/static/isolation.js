// Cross-origin isolation for static hosts without configurable headers (GitHub Pages): a service worker
// scoped to the player directory adds COOP/COEP to same-origin responses. Staged by tools/web/stage_static.py.
self.addEventListener("install", event => event.waitUntil(self.skipWaiting()));
self.addEventListener("activate", event => event.waitUntil(self.clients.claim()));
self.addEventListener("fetch", event => {
    const {request} = event;
    if (new URL(request.url).origin !== self.location.origin ||
        (request.cache === "only-if-cached" && request.mode !== "same-origin")) return;
    event.respondWith((async () => {
        const response = await fetch(request);
        if (!response.ok) return response;
        const headers = new Headers(response.headers);
        headers.set("Cross-Origin-Opener-Policy", "same-origin");
        headers.set("Cross-Origin-Embedder-Policy", "require-corp");
        return new Response(response.body, {status: response.status, statusText: response.statusText, headers});
    })());
});
