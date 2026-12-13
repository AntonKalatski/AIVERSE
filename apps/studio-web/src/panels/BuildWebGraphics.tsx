import { useState } from 'react';
import { Monitor } from 'lucide-react';
import { invoke } from '../bridge';
import type { StudioBuildInfo, StudioSnapshot } from '../types';
import { StudioAlert, StudioBadge, StudioField, StudioSelect } from '../ui';
import { MODE_LABELS, WEB_GRAPHICS_INFO, packSizeText, webGraphicsMode, webGraphicsSummary, type WebGraphicsMode } from './buildWebGraphicsLogic';

type Props = {
  info: StudioBuildInfo; project: string; disabled: boolean;
  saved: (snapshot: StudioSnapshot) => Promise<void>; failed: (message: string) => void;
};

/** Web graphics backend: game.json graphics.web (auto / webgpu / webgl2) and the project's WGSL pack (docs/webgpu.md). */
export default function BuildWebGraphics({info, project, disabled, saved, failed}: Props) {
  const web = info.webGraphics;
  const current = webGraphicsMode(web);
  const [working, setWorking] = useState(false);
  const badge = webGraphicsSummary(web);
  const locked = disabled || working || info.webGraphicsRevision === undefined;
  const choose = async (mode: WebGraphicsMode) => {
    if (locked || mode === current) return;
    setWorking(true);
    try { await saved(await invoke('studio.buildWebGraphics', {project, revision: info.webGraphicsRevision!, mode})); }
    catch (e) { failed(e instanceof Error ? e.message : String(e)); }
    finally { setWorking(false); }
  };
  return <details className="build__card build__protection build__web-graphics-card">
    <summary><Monitor size={13}/> Web graphics <StudioBadge tone={badge.tone}>{badge.label}</StudioBadge></summary>
    <fieldset className="build__protection-form" disabled={locked}>
      <StudioField label="Backend in the browser" htmlFor="build-web-graphics">
        <StudioSelect id="build-web-graphics" value={current} onChange={e => void choose(e.currentTarget.value as WebGraphicsMode)}>
          {(['auto', 'webgpu', 'webgl2'] as const).map(mode => <option key={mode} value={mode}>{MODE_LABELS[mode]}</option>)}
        </StudioSelect>
      </StudioField>
      <small className="build__note">{WEB_GRAPHICS_INFO}</small>
      <small className="build__note">
        {web?.pack ? `WGSL pack: ${web.packPath} (${packSizeText(web.packBytes)})` : `No WGSL pack at ${web?.packPath ?? 'webgpu/shaders.wgslpack'}.`}
      </small>
      {current === 'webgpu' && !web?.pack && <StudioAlert tone="warning">Players get WebGL2 until the WGSL pack is recorded.</StudioAlert>}
    </fieldset>
  </details>;
}
