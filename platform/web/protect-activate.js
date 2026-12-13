// Protected build, online key for Web (docs/protected-build.md). Linked with --pre-js only into Web
// builds whose game.json protection uses keySource "server"; aiversebuild replaces the config line.
//
// Before main() runs (and so before the game mounts its sealed content.rpak) this asks the developer's
// key server for the build's grant, exactly like the native runtime does: POST {schema, build, game}.
// The grant alone does not open the content: the module unwraps it with the build secret compiled into
// the WebAssembly and checks the key check value. With offlineAfterActivation the grant is kept in
// localStorage for later visits. The C++ side reads Module.aiverseGrant / Module.aiverseGrantError
// (engine/pack/ProtectedKey.cpp, fetchServerGrant on __EMSCRIPTEN__).
(function () {
  var AIVERSE_PROTECT = /*AIVERSE_PROTECT_CONFIG*/null;
  if (!AIVERSE_PROTECT) return;
  var cfg = AIVERSE_PROTECT, storeKey = 'aiverse-grant-' + cfg.build;
  function cached() {
    if (!cfg.cache) return null;
    try { return localStorage.getItem(storeKey); } catch (e) { return null; }
  }
  function remember(text) {
    if (!cfg.cache) return;
    try { localStorage.setItem(storeKey, text); } catch (e) { /* private mode: activate on every visit */ }
  }
  var hit = cached();
  if (hit) { Module.aiverseGrant = hit; return; }
  Module.preRun = Module.preRun || [];
  if (typeof Module.preRun === 'function') Module.preRun = [Module.preRun];
  Module.preRun.push(function () {
    addRunDependency('aiverse-protect-activation');
    var done = function () { removeRunDependency('aiverse-protect-activation'); };
    var timer = typeof AbortController !== 'undefined' ? new AbortController() : null;
    var timeout = setTimeout(function () { if (timer) timer.abort(); }, 15000);
    if (Module.setStatus) Module.setStatus('Activating...');
    fetch(cfg.url, {
      method: 'POST', redirect: 'error', cache: 'no-store', credentials: 'omit',
      headers: { 'Content-Type': 'application/json', 'Accept': 'application/json' },
      body: JSON.stringify({ schema: 1, build: cfg.build, game: cfg.game }),
      signal: timer ? timer.signal : undefined
    }).then(function (r) {
      if (r.status !== 200) throw new Error('key server refused activation (HTTP ' + r.status + ')');
      return r.text();
    }).then(function (text) {
      if (text.length > 4096) throw new Error('key server reply too large');
      Module.aiverseGrant = text;
      remember(text);
    }).catch(function (e) {
      Module.aiverseGrantError = e && e.name === 'AbortError' ? 'key server did not answer in time'
        : (e && e.message && /HTTP|too large/.test(e.message) ? e.message : 'no connection to the key server');
    }).then(function () { clearTimeout(timeout); done(); });
  });
})();
