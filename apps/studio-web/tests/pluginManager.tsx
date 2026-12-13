import { createRoot } from 'react-dom/client';
import { invoke } from '../src/bridge';
import PluginManagerPanel from '../src/panels/generated/PluginManagerPanel';

/** Run only in a disposable Studio profile (AIVERSE_STUDIO_PLUGIN_HOME). Each phase uses a fresh desktop process.
 * `plugin` is a catalog id, for example vision-sdk (HTML window) or medical-sdk (native). */
export async function exerciseManager(root: HTMLElement, phase: 'install' | 'update' | 'remove' | 'clean', plugin: string) {
  createRoot(root).render(<PluginManagerPanel/>);
  const status = async () => {
    const s = await invoke('studio.pluginManager', { action: 'status' });
    const p = s.plugins.find(item => item.id === plugin);
    if (!p) throw Error(plugin + ' is not in the catalog');
    return { s, p };
  };
  // The plugin page opens from the list; its buttons are matched by their leading words ("Install · 7.6 MB").
  const section = () => {
    const page = Array.from(root.querySelectorAll('article')).find(node => node.getAttribute('aria-label') === before.p.title);
    if (!page) Array.from(root.querySelectorAll<HTMLButtonElement>('.pm-item')).find(b => b.querySelector('.pm-item__title')?.textContent === before.p.title)?.click();
    return page;
  };
  const wait = async (name: string, click = true) => {
    for (let i = 0; i < 900; i++) {
      await new Promise(resolve => setTimeout(resolve, 200));
      if (root.querySelector('[role=alert]')) throw Error(root.innerText);
      const button = Array.from(section()?.querySelectorAll('button') ?? []).find(b => {
        const text = b.innerText.trim();
        return (text === name || text.startsWith(name + ' ·')) && !b.disabled;
      });
      if (button) { if (click) button.click(); return; }
    }
    throw Error(name + ' timed out ' + root.innerText);
  };
  const before = await status();
  if (phase === 'install') {
    if (before.p.installed) throw Error('Expected a clean profile');
    await wait('Install');
    if (before.p.trust === 'trusted' || before.p.kind === 'native') await wait('Install anyway');
    await wait('Remove', false);
    const after = await status();
    // An HTML window is in the Window menu at once; a native package waits for a restart.
    if (before.p.kind === 'panel' && !after.s.windows.some(w => w.plugin === plugin && w.ready)) throw Error('No window registered');
    if (before.p.kind !== 'panel' && !root.innerText.includes('Restart required')) throw Error(root.innerText);
    return after;
  }
  if (phase === 'update') {
    if (!before.p.update) throw Error('Expected an older release');
    await wait('Update to ' + before.p.latest);
    await wait('Remove', false);
    return status();
  }
  if (phase === 'remove') {
    await wait('Remove');
    await wait('Cancel');
    await wait('Remove');
    await wait('Confirm removal');
    await wait('Install', false);
    const after = await status();
    if (after.s.windows.some(w => w.plugin === plugin)) throw Error('Window still registered');
    return after;
  }
  await wait('Install', false);
  return before;
}
