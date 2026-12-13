import { useState } from 'react';
import { AlertTriangle } from 'lucide-react';
import { invoke } from '../bridge';
import type { StudioBuildInfo, StudioSnapshot } from '../types';
import { StudioAlert, StudioBadge, StudioCheckbox } from '../ui';
import { MARKUP_RELEASE_RISKS, MARKUP_RELEASE_USE, canEnableMarkupRelease, markupReleaseNotes } from './buildMarkupLogic';

type Props = {
  info: StudioBuildInfo; project: string; config: string; disabled: boolean;
  saved: (snapshot: StudioSnapshot) => Promise<void>; failed: (message: string) => void;
};

/** game.json "markup.release": MARKUP, LivePatch and the Agent Bridge in Release builds (docs/markup.md). Off by default. */
export default function BuildMarkup({info, project, config, disabled, saved, failed}: Props) {
  const release = info.markup?.release === true;
  const protectionOn = info.protection?.encryptAssets === true;
  const [working, setWorking] = useState(false);
  const locked = disabled || working || info.markupRevision === undefined;
  const toggle = async (next: boolean) => {
    if (locked || next === release || (next && !canEnableMarkupRelease(protectionOn))) return;
    setWorking(true);
    try { await saved(await invoke('studio.buildMarkup', {project, revision: info.markupRevision!, release: next})); }
    catch (e) { failed(e instanceof Error ? e.message : String(e)); }
    finally { setWorking(false); }
  };
  const notes = markupReleaseNotes(release, protectionOn, config);
  return <details className={'build__card build__markup' + (release ? ' is-danger' : '')} open={release || undefined}>
    <summary>
      <AlertTriangle size={13} className="build__danger-icon" aria-hidden/> MARKUP in Release
      <StudioBadge tone={release ? 'danger' : 'neutral'}>{release ? 'On · not for players' : 'Off'}</StudioBadge>
    </summary>
    <fieldset className="build__protection-form" disabled={locked}>
      <div className="au-row build__danger-row">
        <AlertTriangle size={16} className="build__danger-icon" aria-label="Danger"/>
        <StudioCheckbox label="MARKUP in Release build" checked={release}
          disabled={!release && !canEnableMarkupRelease(protectionOn)}
          onChange={e => void toggle(e.currentTarget.checked)}/>
      </div>
      <p className="build__note">{MARKUP_RELEASE_USE}</p>
      <StudioAlert tone="danger" title="Development back door in a Release build">
        <ul className="build__danger-list">{MARKUP_RELEASE_RISKS.map(r => <li key={r}>{r}</li>)}</ul>
      </StudioAlert>
      {!release && protectionOn && <small className="build__note">Protection is on for this project: turn it off to enable MARKUP in Release.</small>}
      {notes.map(note => <StudioAlert key={note} tone="warning">{note}</StudioAlert>)}
    </fieldset>
  </details>;
}
