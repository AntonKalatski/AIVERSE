// Static-host loader (tools/web/stage_static.py): cross-origin isolation through isolation.js when the host
// sends no COOP/COEP headers (one reload, guarded), then the Emscripten data archive in independently
// cacheable, integrity-checked pieces (startup.json), then the engine runtime (index.js).
(async () => {
    const status = text => (window.Module && Module.setStatus ? Module.setStatus(text) : console.log(text));
    try {
        if (!crossOriginIsolated) {
            if (!navigator.serviceWorker || sessionStorage.getItem("aiverse-isolation-retry"))
                throw Error("This page needs cross-origin isolation (threads). Serve it over HTTPS with COOP and COEP headers, or allow the service worker.");
            await navigator.serviceWorker.register("isolation.js");
            await navigator.serviceWorker.ready;
            sessionStorage.setItem("aiverse-isolation-retry", "1");
            location.reload();
            return;
        }
        sessionStorage.removeItem("aiverse-isolation-retry");
        const response = await fetch("startup.json", {cache: "no-cache"});
        if (!response.ok) throw Error("Could not load startup.json.");
        const {size, parts} = await response.json();
        let data = new Uint8Array(size);
        let queued = 0, loaded = 0;
        async function worker() {
            while (queued < parts.length) {
                const {path, offset, length, integrity} = parts[queued++];
                const r = await fetch(path, {cache: "force-cache", integrity});
                if (!r.ok) throw Error("Could not download " + path);
                const bytes = new Uint8Array(await r.arrayBuffer());
                if (bytes.length !== length) throw Error("Incomplete download: " + path);
                data.set(bytes, offset);
                loaded += length;
                status("Downloading data... (" + loaded + "/" + size + ")");
            }
        }
        await Promise.all(Array.from({length: Math.min(4, parts.length)}, worker));
        Module.getPreloadedPackage = (_, expected) => {
            if (!data || expected !== data.length) throw Error("Data archive size mismatch.");
            const buffer = data.buffer;
            data = null;
            return buffer;
        };
        const script = document.createElement("script");
        script.src = "index.js";
        script.onerror = () => status("Could not load index.js.");
        document.body.append(script);
    } catch (error) {
        status(error.message);
        console.error("[stage] " + error.message);
    }
})();
