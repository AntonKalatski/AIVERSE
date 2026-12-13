import {useLocale,tr} from '../locale';
import { AlertTriangle, CircleX, Dot, Undo2 } from 'lucide-react';
import type { StudioGameState, StudioSnapshot } from '../types';
import BuildStatus from './BuildStatus';
import { ExtensionSlot, StudioPart } from './ExtensionSlot';

/** Status bar: problems (opens Console), unsaved map, build progress, selection, simulation state, host. */
export default function StudioStatusBar({ undoMove, onMaps, mapsLabel, snapshot, connected, game, action = '', onOpenConsole, onOpenBuild }: {
  undoMove?:()=>void; onMaps:()=>void; mapsLabel:string;
  snapshot: StudioSnapshot | null; connected: boolean; game: StudioGameState | null; action?: string; onOpenConsole: () => void;
  onOpenBuild: () => void;
}) {
  const locale=useLocale();
  const logs = snapshot?.logs ?? [];
  const errors = logs.filter(l => l.level === 'error').length + (game?.scriptErrors?.length ?? 0);
  const warnings = logs.filter(l => l.level === 'warning').length;
  const map = snapshot?.scene.name || snapshot?.project.name || '';
  const slotProps = { projectPath: snapshot?.project.path ?? '', selectedId: snapshot?.selectedId ?? null, playing: !!game?.active };
  return <StudioPart part="statusbar" props={slotProps}><footer className="statusbar studio-statusbar">
    <button type="button" className="studio-statusbar__problems" onClick={onMaps}>{mapsLabel}</button>
    <button type="button" className={'studio-statusbar__problems' + (errors ? ' has-errors' : '')}
      onClick={onOpenConsole} title="Open Console">
      <CircleX size={12}/> {errors} {errors === 1 ? 'error' : 'errors'}
      <AlertTriangle size={12} className="studio-statusbar__warn"/> {warnings}
    </button>
    {undoMove&&<button type="button" className="studio-statusbar__problems dock-undo" onClick={undoMove}>
      <Undo2 size={12}/>{tr(locale,'Undo panel move')}
    </button>}
    {map && <span className="studio-statusbar__map">{map}{snapshot?.project.dirty
      ? <b className="studio-statusbar__dirty"><Dot size={16}/>unsaved</b> : <span className="studio-statusbar__saved"> · saved</span>}</span>}
    {action && <span className="studio-statusbar__action" aria-live="polite">{action}</span>}
    {connected && snapshot?.project.path && <BuildStatus project={snapshot.project.path} onOpenBuild={onOpenBuild}/>}
    <ExtensionSlot slot="statusbar.left" props={slotProps}/>
    <span className="studio-statusbar__spacer"/>
    {snapshot?.selectedId && <span>Selected: {snapshot.scene.entities.find(e => e.id === snapshot.selectedId)?.name ?? snapshot.selectedId}</span>}
    {game?.active
      ? <span className="studio-statusbar__mono">{game.paused ? 'paused' : 'playing'} · tick {game.tick}</span>
      : <span className="studio-statusbar__mono">edit mode</span>}
    <ExtensionSlot slot="statusbar.right" props={slotProps}/>
    <span className={connected ? 'studio-statusbar__host is-on' : 'studio-statusbar__host'}>● {connected ? 'Native host' : 'Preview'}</span>
  </footer></StudioPart>;
}
