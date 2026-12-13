import { useState } from 'react';
import { ShieldCheck, ShieldOff } from 'lucide-react';
import { invoke } from '../bridge';
import type { StudioBuildInfo, StudioProtection, StudioSnapshot } from '../types';
import { StudioAlert, StudioBadge, StudioButton, StudioCheckbox, StudioField, StudioInput, StudioSelect } from '../ui';
import { ANTIDEBUG_INFO, MODES, OBFUSCATE_INFO, STRIP_INFO, modeChanges, protectionDiff, protectionMode, protectionNotes, protectionSettings, validKeyServer,
  type ProtectionMode } from './buildProtectionLogic';

type Props = {
  info: StudioBuildInfo; project: string; target: string; config: string; disabled: boolean;
  saved: (snapshot: StudioSnapshot) => Promise<void>; failed: (message: string) => void;
};

/** Protected build: game.json "protection" (docs/protected-build.md). Off by default; Release only. */
export default function BuildProtection(props: Props) {
  const saved = protectionSettings(props.info.protection);
  const mode = protectionMode(saved);
  return <details className="build__card build__protection" open={mode !== 'off' || undefined}>
    <summary>
      {mode === 'off' ? <ShieldOff size={13}/> : <ShieldCheck size={13}/>} Protection
      <StudioBadge tone={mode === 'off' ? 'neutral' : 'success'}>{MODES[mode].label}</StudioBadge>
    </summary>
    <ProtectionForm key={JSON.stringify([props.project, props.info.protectionRevision])} {...props} saved={props.saved} savedSettings={saved}/>
  </details>;
}

function ProtectionForm({info, project, target, config, disabled, saved, failed, savedSettings}: Props & {savedSettings: StudioProtection}) {
  const [draft, setDraft] = useState<StudioProtection>(savedSettings);
  const [working, setWorking] = useState(false);
  const mode = protectionMode(draft);
  const changes = protectionDiff(savedSettings, draft);
  const dirty = Object.keys(changes).length > 0;
  const markupRelease = info.markup?.release === true;
  const notes = protectionNotes(draft, target, config, markupRelease);
  const serverInvalid = mode === 'strengthened' && !validKeyServer(draft.keyServer);
  const locked = disabled || working || info.protectionRevision === undefined;
  const set = (next: Partial<StudioProtection>) => setDraft(previous => ({...previous, ...next}));
  const apply = async () => {
    if (locked || !dirty || serverInvalid || (info.markup?.release === true && mode !== 'off')) return;
    setWorking(true);
    try {
      const next = await invoke('studio.buildProtection', {project, revision: info.protectionRevision!, changes});
      await saved(next);
    } catch (e) { failed(e instanceof Error ? e.message : String(e)); }
    finally { setWorking(false); }
  };
  const about = MODES[mode];
  return <fieldset className="build__protection-form" disabled={locked}>
    <p className="build__note">Raises the cost of unpacking and copying your game. Nothing on a player's device is unbreakable:
      choose how much protection this project needs. Applies to Release builds only.</p>
    <StudioField label="Mode" htmlFor="build-protection-mode">
      <StudioSelect id="build-protection-mode" value={mode} onChange={e => set(modeChanges(e.target.value as ProtectionMode))}>
        {(Object.keys(MODES) as ProtectionMode[]).map(id => <option key={id} value={id}>{MODES[id].label}</option>)}
      </StudioSelect>
    </StudioField>
    <dl className="build__protection-about" aria-label={'What ' + about.label + ' does'}>
      <dt>What it does</dt><dd>{about.does}</dd>
      <dt>Result</dt><dd>{about.outcome}</dd>
      <dt>Cost</dt><dd>{about.cost}</dd>
    </dl>
    {mode !== 'off' && <>
      <StudioCheckbox label="Strip code symbols (hide function names)" checked={draft.stripSymbols}
        onChange={e => set({stripSymbols: e.currentTarget.checked})}/>
      <small className="build__note">{STRIP_INFO}</small>
      <StudioCheckbox label="Obfuscate code (new seed every build)" checked={draft.obfuscateCode}
        onChange={e => set({obfuscateCode: e.currentTarget.checked})}/>
      <small className="build__note">{OBFUSCATE_INFO}</small>
      <StudioCheckbox label="Refuse to run under a debugger" checked={draft.antiDebug}
        onChange={e => set({antiDebug: e.currentTarget.checked})}/>
      <small className="build__note">{ANTIDEBUG_INFO}</small>
    </>}
    {mode === 'strengthened' && <>
      <StudioField label="Key server address" htmlFor="build-protection-server"
        hint="The game sends its build id here on first launch and receives its activation."
        error={draft.keyServer && serverInvalid ? 'Use https://… (plain http only for localhost testing).' : undefined}>
        <StudioInput id="build-protection-server" type="url" placeholder="https://keys.example.com/activate" value={draft.keyServer}
          aria-invalid={serverInvalid} onChange={e => set({keyServer: e.target.value.trim()})}/>
      </StudioField>
      <StudioCheckbox label="Start offline after the first activation" checked={draft.offlineAfterActivation}
        onChange={e => set({offlineAfterActivation: e.currentTarget.checked})}/>
      <small className="build__note">{draft.offlineAfterActivation
        ? 'The activation is kept on the device: later launches work without the internet.'
        : 'Every launch asks the key server: the game never starts offline, and revoking a build stops it at once.'}</small>
    </>}
    {notes.map(note => <StudioAlert key={note} tone="warning">{note}</StudioAlert>)}
    <div className="au-row">
      <StudioButton size="sm" variant="primary" disabled={!dirty || serverInvalid || (markupRelease && mode !== 'off')} loading={working} onClick={() => void apply()}>
        Apply protection settings</StudioButton>
      {dirty && <StudioButton size="sm" onClick={() => setDraft(savedSettings)}>Discard</StudioButton>}
    </div>
  </fieldset>;
}
