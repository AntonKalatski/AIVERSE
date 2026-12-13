// Hello Studio: a sandboxed Studio plugin (aiverse-studio-plugin-1). It runs in an isolated frame and reaches the
// project only through the permissions in plugin.json. Install it in Plugin Manager > Dev mode > Install from folder.

export function activate(studio) {
  // A menu item: runs in the plugin frame; studio.invoke is checked against "project.read".
  studio.menus.add('window', {
    id: 'count',
    label: 'Hello Studio: count entities',
    run: async () => {
      const snapshot = await studio.invoke('studio.snapshot', {});
      studio.log.info('entities in the open map:', (snapshot.entities || []).length);
    },
  });
  // A line in the status bar: one small frame per place, drawn by mountSlot below.
  studio.slots.add('statusbar.right', { id: 'hello', height: 20 });
  // A JS operation agents call over MCP while the plugin runs (name starts with the plugin id, "-" becomes "_").
  studio.ops.register('hello_studio_count', async () => {
    const snapshot = await studio.invoke('studio.snapshot', {});
    return { entities: (snapshot.entities || []).length };
  });
}

export function mountSlot(slot, element, studio) {
  const label = document.createElement('span');
  label.style.cssText = 'font-size:11px;color:var(--aiverse-muted);line-height:20px;padding:0 6px';
  label.textContent = studio.locale() === 'ru' ? 'Привет из плагина' : 'Hello from a plugin';
  element.appendChild(label);
}
