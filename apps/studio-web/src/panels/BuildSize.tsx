import { useState } from 'react';
import { PackageMinus } from 'lucide-react';
import { invoke } from '../bridge';
import type { StudioBuildInfo, StudioSnapshot } from '../types';
import { StudioAlert, StudioBadge, StudioButton, StudioCheckbox } from '../ui';
import { ABI_INFO, MODULES_INFO, OPTIMIZE_INFO, buildSizeDiff, buildSizeSettings, buildSizeSummary, type BuildSizeSettings } from './buildSizeLogic';

type Props = {
  info: StudioBuildInfo; project: string; target: string; disabled: boolean;
  saved: (snapshot: StudioSnapshot) => Promise<void>; failed: (message: string) => void;
};

/** Shipped build size: game.json "packaging" optimizeSize, engineModules auto, Android ABIs (docs/build-size.md). */
export default function BuildSize(props: Props) {
  const saved = buildSizeSettings(props.info.size);
  return <details className="build__card build__protection build__size-card" open={saved.engineModules === 'all' || undefined}>
    <summary><PackageMinus size={13}/> Size <StudioBadge tone={saved.optimizeSize ? 'success' : 'neutral'}>{buildSizeSummary(saved)}</StudioBadge></summary>
    <SizeForm key={JSON.stringify([props.project, props.info.sizeRevision])} {...props} savedSettings={saved}/>
  </details>;
}

function SizeForm({info, project, target, disabled, saved, failed, savedSettings}: Props & {savedSettings: BuildSizeSettings}) {
  const [draft, setDraft] = useState<BuildSizeSettings>(savedSettings);
  const [working, setWorking] = useState(false);
  const changes = buildSizeDiff(savedSettings, draft);
  const dirty = Object.keys(changes).length > 0;
  const locked = disabled || working || info.sizeRevision === undefined;
  const set = (next: Partial<BuildSizeSettings>) => setDraft(previous => ({...previous, ...next}));
  const apply = async () => {
    if (locked || !dirty) return;
    setWorking(true);
    try { await saved(await invoke('studio.buildSize', {project, revision: info.sizeRevision!, changes})); }
    catch (e) { failed(e instanceof Error ? e.message : String(e)); }
    finally { setWorking(false); }
  };
  return <fieldset className="build__protection-form" disabled={locked}>
    <StudioCheckbox label="Optimise Release size" checked={draft.optimizeSize} onChange={e => set({optimizeSize: e.currentTarget.checked})}/>
    <small className="build__note">{OPTIMIZE_INFO}</small>
    {draft.engineModules === 'custom'
      ? <small className="build__note">Engine modules: the project lists them itself (packaging.engineModules).</small>
      : <>
        <StudioCheckbox label="Select engine modules automatically" checked={draft.engineModules === 'auto'}
          onChange={e => set({engineModules: e.currentTarget.checked ? 'auto' : 'all'})}/>
        <small className="build__note">{MODULES_INFO}</small>
      </>}
    {target === 'android' && <>
      <StudioCheckbox label="Include x86_64 (Android emulator)" checked={draft.androidEmulatorAbi}
        onChange={e => set({androidEmulatorAbi: e.currentTarget.checked})}/>
      <small className="build__note">{ABI_INFO}</small>
    </>}
    {!draft.optimizeSize && <StudioAlert tone="warning">Release builds of this project keep unused code and symbols.</StudioAlert>}
    <div className="au-row">
      <StudioButton size="sm" variant="primary" disabled={!dirty} loading={working} onClick={() => void apply()}>Apply size settings</StudioButton>
      {dirty && <StudioButton size="sm" onClick={() => setDraft(savedSettings)}>Discard</StudioButton>}
    </div>
  </fieldset>;
}
