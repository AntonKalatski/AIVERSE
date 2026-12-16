import loadEngine from './engine.js';

const byId = id => document.getElementById(id);
const form = document.querySelector('form');
const status = document.querySelector('[role=status]');
const canvas = byId('sky');
const ru = navigator.language.startsWith('ru');
if (ru) {
  document.documentElement.lang = 'ru';
  document.querySelectorAll('[data-ru]').forEach(node => node.textContent = node.dataset.ru);
}
function displayValues() {
  byId('angle').value = byId('sun').value + '°';
  byId('percent').value = byId('cover').value + '%';
}
displayValues();
const failure = ru ? 'Для показа неба нужны WebGL 2 и поддержка HDR (RGBA16F).' :
  'The sky requires WebGL 2 with HDR render targets (RGBA16F).';
async function start() {
  const engine = await loadEngine({canvas});
  let pending = false;
  function paint() {
    pending = false;
    displayValues();
    const ok = engine._drawSky(+byId('quality').value, Number(byId('rays').checked),
      +byId('sun').value, +byId('cover').value / 100);
    status.textContent = ok ? (ru ? 'На GPU действует лимит Low. Объёмные лучи отключены.' :
      'GPU budget capped at Low. Volumetric god rays are off.') : failure;
    canvas.dataset.state = ok ? 'ready' : 'error';
  }
  function schedule() {
    if (!pending) requestAnimationFrame(paint);
    pending = true;
  }
  form.addEventListener('input', schedule);
  form.addEventListener('reset', schedule);
  canvas.addEventListener('webglcontextlost', event => {
    event.preventDefault();
    canvas.dataset.state = 'lost';
    status.textContent = ru ? 'Потеряно соединение с GPU.' : 'GPU context lost.';
  });
  canvas.addEventListener('webglcontextrestored', () => location.reload());
  paint();
}
start().catch(error => {
  status.textContent = failure;
  console.error(error);
});
