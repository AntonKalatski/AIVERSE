// Test-only Emscripten --pre-js. Keep the capture in this page's MEMFS.
// The browser fixture reads only the known output after the client reports completion.
(function () {
  const capture = '/pulse-web.jsonl';
  Module['preRun'] = Module['preRun'] || [];
  if (typeof Module['preRun'] === 'function') Module['preRun'] = [Module['preRun']];
  Module['preRun'].push(function () {
    ENV['AIVERSE_SEED'] = '1';
    ENV['AIVERSE_PULSE_CAPTURE'] = capture;
    ENV['AIVERSE_PULSE_THRESHOLD_MS'] = '0';
    ENV['AIVERSE_PULSE_WEB_FRAMES'] = '16';
    window['readPulseTestCapture'] = function () {
      const size = FS.stat(capture).size;
      if (size <= 0 || size > 16 * 1024 * 1024) throw new Error('Invalid PULSE capture size');
      return FS.readFile(capture, {encoding: 'utf8'});
    };
  });
}());
