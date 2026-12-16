// Inlined before the stylesheets, including on the static home and devlog pages.
(() => {
  const key = 'aiverse.site.theme';
  const system = matchMedia('(prefers-color-scheme: dark)');
  const root = document.documentElement;
  const meta = document.querySelector('meta[name="theme-color"]');
  let choice = 'system';
  let picker;

  function apply(value) {
    choice = value === 'light' || value === 'dark' ? value : 'system';
    const dark = choice === 'system' ? system.matches : choice === 'dark';
    root.dataset.theme = dark ? 'dark' : 'light';
    meta.content = dark ? '#191715' : '#F3EFE8';
    if (picker) picker.value = choice;
  }

  function restore() {
    // When storage is disabled the control still works for the current page.
    try { apply(localStorage.getItem(key)); }
    catch { apply(choice); }
  }
  restore();
  system.addEventListener('change', () => apply(choice));
  window.addEventListener('storage', event => {
    if (event.key === key || event.key === null) restore();
  });
  window.addEventListener('pageshow', event => {
    if (event.persisted) restore();
  });
  document.addEventListener('DOMContentLoaded', () => {
    picker = document.getElementById('site-theme');
    picker.value = choice;
    picker.addEventListener('change', () => {
      apply(picker.value);
      try {
        if (choice === 'system') localStorage.removeItem(key);
        else localStorage.setItem(key, choice);
      } catch { /* Storage is optional. */ }
    });
  });
})();
