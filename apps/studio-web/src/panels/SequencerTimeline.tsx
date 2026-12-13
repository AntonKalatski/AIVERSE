import type { KeyboardEvent } from 'react';
import type { Lane, Selection } from './motionDirectorModel';
import './SequencerTimeline.css';

/** Generic sequencer timeline: ruler with scrub, lanes of keys and ranges, selection. Track semantics belong to the
 *  owner (Motion Director today; camera and event tracks reuse the same component). Keys are selected with a click
 *  and moved with the keyboard (arrow = one frame, Shift + arrow = ten frames); this is ordinary widget editing,
 *  no pointer gesture resolver. */
export default function SequencerTimeline({ lanes, duration, fps, time, selection, onScrub, onSelect, onNudge, onDelete, label }: {
  lanes: Lane[]; duration: number; fps: number; time: number; selection: Selection | null;
  onScrub: (time: number) => void; onSelect: (selection: Selection | null) => void;
  onNudge?: (selection: Selection, frames: number) => void; onDelete?: (selection: Selection) => void; label: string;
}) {
  const span = Math.max(duration, 1e-3);
  const pct = (t: number) => Math.max(0, Math.min(100, (t / span) * 100)) + '%';
  const ticks: number[] = [];
  const step = duration > 20 ? 5 : duration > 6 ? 1 : 0.5;
  for (let t = 0; t <= duration + 1e-6; t += step) ticks.push(Number(t.toFixed(3)));
  const keyDown = (event: KeyboardEvent, sel: Selection) => {
    if (event.key === 'Escape') { onSelect(null); return; }
    if (event.key === 'Delete' || event.key === 'Backspace') { if (onDelete) { event.preventDefault(); onDelete(sel); } return; }
    if (!onNudge || (event.key !== 'ArrowLeft' && event.key !== 'ArrowRight')) return;
    event.preventDefault();
    onNudge(sel, (event.key === 'ArrowLeft' ? -1 : 1) * (event.shiftKey ? 10 : 1));
  };
  return <div className="seq" role="group" aria-label={label}>
    <div className="seq__ruler">
      <span className="seq__corner">{time.toFixed(2)} s · frame {Math.round(time * fps)}</span>
      <div className="seq__scale">
        {ticks.map(t => <i key={t} style={{ left: pct(t) }}><b>{t}</b></i>)}
        <input type="range" aria-label="Sequence time" aria-valuetext={time.toFixed(2) + ' seconds'} min={0} max={span}
          step={1 / fps} value={Math.min(time, span)} onChange={e => onScrub(Number(e.target.value))}/>
        <span className="seq__playhead" style={{ left: pct(time) }} aria-hidden="true"/>
      </div>
    </div>
    <div className="seq__lanes">
      {!lanes.length && <p className="seq__empty">No tracks yet. Add a root path, a target or a key pose.</p>}
      {lanes.map(lane => <div key={lane.id} className={'seq__lane seq__lane--' + lane.kind}>
        <span className="seq__label" title={lane.label}>{lane.label}</span>
        <div className="seq__track" onClick={event => {
          if (event.target !== event.currentTarget) return;
          const r = event.currentTarget.getBoundingClientRect();
          if (r.width) onScrub(Math.round(((event.clientX - r.left) / r.width) * span * fps) / fps);
        }}>
          <span className="seq__playhead" style={{ left: pct(time) }} aria-hidden="true"/>
          {lane.items.map(item => {
            const selected = selection?.lane === lane.id && selection.item === item.index;
            const sel = { lane: lane.id, item: item.index };
            const ranged = item.end !== undefined;
            return <button key={item.index} type="button"
              className={'seq__item' + (ranged ? ' seq__item--range' : '') + (item.flag ? ' seq__item--' + item.flag : '')}
              style={ranged ? { left: pct(item.start), width: `calc(${pct(item.end!)} - ${pct(item.start)})` } : { left: pct(item.start) }}
              aria-pressed={selected}
              aria-label={`${lane.label}: ${item.label} at ${item.start.toFixed(2)} s`}
              title={`${item.label} · ${item.start.toFixed(2)} s${ranged ? ' – ' + item.end!.toFixed(2) + ' s' : ''}`}
              onKeyDown={e => keyDown(e, sel)}
              onClick={() => { onSelect(sel); onScrub(item.start); }}>{ranged ? <span>{item.label}</span> : null}</button>;
          })}
        </div>
      </div>)}
    </div>
  </div>;
}
