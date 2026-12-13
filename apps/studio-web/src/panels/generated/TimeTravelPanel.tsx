import { useEffect, useRef, useState } from 'react';
import type { StudioSnapshot } from '../../types';
import { invoke, nativeConnected } from '../../bridge';
import { StudioPanel, StudioSection, StudioButton, StudioBadge, StudioAlert, StudioEmptyState, StudioInput, StudioSelect, StudioTabs, StudioField } from '../../ui';
import './TimeTravelPanel.css';

// Time Travel: a replay of the project opened at any tick (engine/net/lockstep/TimeTravel.h, docs/time-travel.md).
// Scrub or step through the match, read the simulation state at the tick (sections, entities, components, values),
// see the recorded inputs, find the first tick where two runs differ and what differs, compare with another
// machine's checksum trace, and check that snapshot restores and saves reproduce the straight run.
// Every action is a timetravel_* operation, the same ones agents use through MCP.

type CompareStatus = { replay: string; tick: number; endTick: number; checksum: string; equal: boolean };
type Status = {
  open: boolean; replay?: string; tick?: number; endTick?: number; tickRate?: number; checksum?: string;
  recordedChecksum?: string; matchesRecording?: boolean; keyframes?: number; commandsHere?: number; numericMode?: string;
  compare?: CompareStatus; timeline?: Timeline;
};
type Timeline = { checkpoints: number[]; commandTicks: number[]; commands: number };
type Value = { component?: string; kind: string; value: string };
type Section = { section: string; id?: number; hash: string; valueCount: number; values: Value[] };
type StateResult = { tick: number; checksum: string; total: number; offset: number; sections: Section[] };
type Command = { tick: number; player: number; type: number; seq: number; units: number; target?: number; param?: number; args?: number };
type DiffSection = { kind: string; section: string; id?: number; component?: string; valueIndex?: number; valueA?: string; valueB?: string };
type Divergence = {
  comparable: boolean; problem?: string; diverged?: boolean; tick?: number; lastEqualTick?: number; comparedTicks?: number;
  checksumA?: string; checksumB?: string; differingSections?: number; sections?: DiffSection[]; summary?: string;
  traceLabel?: string; report?: string; status?: Status;
};
type RestoreResult = { ok: boolean; kind: string; restores: number; problem?: string; restoredAt?: number; divergence?: Divergence; checkedTicks?: number };
type Tab = 'state' | 'commands' | 'compare' | 'checks';
const STEPS = [-100, -10, -1, 1, 10, 100];
const PAGE = 60;

function groupValues(values: Value[]): Array<{component: string; values: string[]}> {
  const out: Array<{component: string; values: string[]}> = [];
  for (const v of values) {
    const c = v.component ?? '';
    if (!out.length || out[out.length - 1].component !== c) out.push({component: c, values: []});
    out[out.length - 1].values.push(v.value);
  }
  return out;
}

function TimelineBar({status, divergence, onSeek}:{status:Status; divergence:number|null; onSeek:(tick:number)=>void}) {
  const end = Math.max(1, status.endTick ?? 1), t = status.tick ?? 0, tl = status.timeline;
  const x = (tick:number) => 4 + 592 * Math.min(1, Math.max(0, tick / end));
  return <svg className="time-travel-timeline" viewBox="0 0 600 34" preserveAspectRatio="none" role="slider" aria-label="Replay timeline"
    aria-valuemin={0} aria-valuemax={end} aria-valuenow={t} tabIndex={-1}
    onClick={e => { const r = e.currentTarget.getBoundingClientRect(); onSeek(Math.round(Math.min(1, Math.max(0, (e.clientX - r.left - r.width * 4 / 600) / (r.width * 592 / 600))) * end)); }}>
    <rect x={4} y={14} width={592} height={6} className="time-travel-track"/>
    <rect x={4} y={14} width={Math.max(0, x(t) - 4)} height={6} className="time-travel-played"/>
    {tl?.checkpoints.map(c => <line key={'c' + c} x1={x(c)} x2={x(c)} y1={22} y2={30} className="time-travel-checkpoint"/>)}
    {tl?.commandTicks.map(c => <circle key={'i' + c} cx={x(c)} cy={9} r={1.4} className="time-travel-input"/>)}
    <line x1={x(t)} x2={x(t)} y1={1} y2={33} className="time-travel-cursor"/>
    {divergence !== null && <g className="time-travel-divergence"><line x1={x(divergence)} x2={x(divergence)} y1={6} y2={32}/>
      <polygon points={(x(divergence) - 5) + ',0 ' + (x(divergence) + 5) + ',0 ' + x(divergence) + ',7'}/></g>}
  </svg>;
}

function DivergenceView({d, onGo}:{d:Divergence; onGo:(tick:number)=>void}) {
  if (!d.comparable) return <StudioAlert tone="warning">{d.problem}</StudioAlert>;
  if (!d.diverged) return <StudioAlert tone="success">{'No difference in ' + (d.comparedTicks ?? 0) + ' compared ticks (up to tick ' + d.tick + ').'}</StudioAlert>;
  return <div className="au-stack">
    <div className="time-travel-summary">
      <div>First divergent tick <strong>{d.tick}</strong></div>
      <div>Last equal tick <strong>{d.lastEqualTick}</strong></div>
      <div>Checksums <strong className="time-travel-mono">{d.checksumA} · {d.checksumB}</strong></div>
      <div><StudioButton size="sm" onClick={() => onGo(d.tick ?? 0)}>Go to tick {d.tick}</StudioButton></div>
    </div>
    {d.sections && d.sections.length > 0 && <div className="time-travel-scroll"><table className="time-travel-table">
      <thead><tr><th>section</th><th>entity</th><th>component</th><th>value</th><th>A</th><th>B</th></tr></thead>
      <tbody>{d.sections.map((s, i) => <tr key={i} className={i === 0 ? 'time-travel-first' : ''}>
        <td>{s.section}{s.kind !== 'changed' ? ' (' + (s.kind === 'onlyA' ? 'only A' : 'only B') + ')' : ''}</td>
        <td className="time-travel-mono">{s.id !== undefined ? '#' + s.id.toString(16) : ''}</td>
        <td>{s.component ?? ''}</td><td>{s.valueIndex ?? ''}</td>
        <td className="time-travel-mono">{s.valueA ?? ''}</td><td className="time-travel-mono">{s.valueB ?? ''}</td>
      </tr>)}</tbody></table></div>}
    {d.sections === undefined && <small>The other machine's state is not here: write a desync report at this tick on both machines and compare them (Lockstep panel).</small>}
  </div>;
}

function Debugger({projectPath}:{projectPath:string}) {
  const [status, setStatus] = useState<Status>({open: false}), [error, setError] = useState(''), [busy, setBusy] = useState('');
  const [replay, setReplay] = useState('replays/match.rpl'), [compare, setCompare] = useState('');
  const [tab, setTab] = useState<Tab>('state'), [goto, setGoto] = useState('');
  const [scrub, setScrub] = useState<number|null>(null);
  const [detail, setDetail] = useState<1|2>(2), [filter, setFilter] = useState(''), [state, setState] = useState<StateResult|null>(null), [expanded, setExpanded] = useState<Set<string>>(new Set());
  const [commands, setCommands] = useState<Command[]>([]);
  const [stride, setStride] = useState('16'), [divergence, setDivergence] = useState<Divergence|null>(null);
  const [tracePath, setTracePath] = useState('replays/other.trace'), [traceOut, setTraceOut] = useState('replays/this.trace'), [traceNote, setTraceNote] = useState('');
  const [restoreKind, setRestoreKind] = useState<'snapshot'|'save'>('snapshot'), [every, setEvery] = useState('100'), [windowTicks, setWindowTicks] = useState('20');
  const [restore, setRestore] = useState<RestoreResult|null>(null);
  const timeline = useRef<Timeline|undefined>(undefined), lock = useRef(false);
  const connected = nativeConnected();

  async function op<T>(name:string, params:Record<string, unknown>, label:string): Promise<T|null> {
    if (lock.current) return null;
    lock.current = true; setBusy(label);
    try {
      const reply = await invoke('studio.op', {op: name, params, expectedProject: projectPath});
      setError('');
      return reply.result as T;
    } catch (e) { setError(e instanceof Error ? e.message : String(e)); return null; }
    finally { lock.current = false; setBusy(''); }
  }
  function apply(s:Status|undefined) {
    if (!s) return;
    if (s.timeline) timeline.current = s.timeline;
    setStatus({...s, timeline: s.timeline ?? timeline.current});
  }
  useEffect(() => {
    if (!connected || !projectPath) return;
    void op<Status>('timetravel_status', {timeline: true}, 'Reading').then(s => apply(s ?? undefined));
  }, [projectPath, connected]);
  // State and commands follow the tick.
  useEffect(() => {
    if (!status.open) { setState(null); setCommands([]); return; }
    if (tab === 'state') void loadState(0);
    if (tab === 'commands') void loadCommands();
  }, [status.open, status.tick, status.replay, tab, detail]);

  async function open() {
    setDivergence(null); setRestore(null); setTraceNote('');
    const s = await op<Status>('timetravel_open', compare.trim() ? {replay: replay.trim(), compare: compare.trim()} : {replay: replay.trim()}, 'Opening');
    if (s) apply(s);
  }
  async function close() { const s = await op<Status>('timetravel_close', {}, 'Closing'); if (s) { timeline.current = undefined; apply(s); setDivergence(null); } }
  async function seek(params:Record<string, unknown>) { const s = await op<Status>('timetravel_seek', params, 'Seeking'); if (s) apply(s); setScrub(null); }
  async function loadState(offset:number) {
    const r = await op<StateResult>('timetravel_state', {detail, filter, offset, limit: PAGE, maxValues: 64}, 'Reading state');
    if (!r) return;
    setState(prev => offset > 0 && prev ? {...r, sections: [...prev.sections, ...r.sections]} : r);
  }
  async function loadCommands() {
    const t = status.tick ?? 0;
    const r = await op<{commands: Command[]}>('timetravel_commands', {from: Math.max(0, t - 20), to: t + 20, limit: 400}, 'Reading inputs');
    if (r) setCommands(r.commands);
  }
  async function findDivergence() {
    const r = await op<Divergence>('timetravel_find_divergence', {stride: Math.max(1, Number(stride) || 1)}, 'Comparing runs');
    if (r) { setDivergence(r); apply(r.status); }
  }
  async function traceCompare() {
    const r = await op<Divergence>('timetravel_trace_compare', {trace: tracePath.trim(), reportOut: 'desync/time-travel-here.desync'}, 'Comparing with trace');
    if (r) { setDivergence(r); apply(r.status); setTraceNote(r.report ? 'Desync report at the divergent tick: ' + r.report : ''); }
  }
  async function traceWrite() {
    const r = await op<{ticks:number; status:Status}>('timetravel_trace_write', {out: traceOut.trim()}, 'Writing trace');
    if (r) { apply(r.status); setTraceNote('Wrote ' + r.ticks + ' tick checksums to ' + traceOut.trim()); }
  }
  async function restoreCheck() {
    const r = await op<RestoreResult>('timetravel_restore_check', {replay: status.replay ?? replay.trim(), kind: restoreKind,
      every: Math.max(1, Number(every) || 100), window: Math.max(1, Number(windowTicks) || 20)}, 'Checking restores');
    if (r) setRestore(r);
  }

  const end = status.endTick ?? 0, tick = scrub ?? status.tick ?? 0, rate = status.tickRate ?? 20;
  const divTick = divergence?.diverged ? divergence.tick ?? null : null;
  const idle = !busy;
  return <StudioPanel title="Time Travel" eyebrow="RUNTIME / REPLAY DEBUGGER" subtitle="Rewind a replay tick by tick, inspect the state, find where runs diverge"
    actions={<StudioBadge tone={status.open ? 'accent' : 'neutral'}>{busy ? busy + '…' : status.open ? 'Replay open' : 'No replay'}</StudioBadge>}>
    <div className="au-stack time-travel">
      {!projectPath ? <StudioEmptyState title="Open a project"/> : !connected ? <StudioEmptyState title="Native Studio required"/> : null}
      {error && <StudioAlert tone="danger">{error}</StudioAlert>}
      {projectPath && connected && <StudioSection title="Replay">
        <div className="time-travel-open">
          <StudioField label="Replay (project-relative .rpl)"><StudioInput value={replay} onChange={e => setReplay(e.target.value)} spellCheck={false}/></StudioField>
          <StudioField label="Compare with (optional, same match)"><StudioInput value={compare} placeholder="replays/other.rpl" onChange={e => setCompare(e.target.value)} spellCheck={false}/></StudioField>
          <div className="time-travel-row">
            <StudioButton variant="primary" disabled={!idle || !replay.trim()} onClick={() => void open()}>Open</StudioButton>
            <StudioButton disabled={!idle || !status.open} onClick={() => void close()}>Close</StudioButton>
          </div>
        </div>
      </StudioSection>}
      {status.open && <>
        <div className="time-travel-summary">
          <div>Tick <strong>{tick} / {end}</strong></div>
          <div>Time <strong>{(tick / rate).toFixed(2)} s</strong></div>
          <div>Checksum <strong className="time-travel-mono">{status.checksum}</strong></div>
          <div>Recording {status.recordedChecksum === undefined ? <strong>no checkpoint here</strong> :
            status.matchesRecording ? <StudioBadge tone="success">matches</StudioBadge> : <StudioBadge tone="danger">differs</StudioBadge>}</div>
          {status.compare && <div>Compared replay {status.compare.equal ? <StudioBadge tone="success">same state</StudioBadge> : <StudioBadge tone="warning">differs</StudioBadge>}</div>}
          <div>Inputs at this tick <strong>{status.commandsHere ?? 0}</strong></div>
          <div>Keyframes <strong>{status.keyframes ?? 0}</strong></div>
        </div>
        <TimelineBar status={{...status, tick}} divergence={divTick} onSeek={t => { if (idle) void seek({tick: t}); }}/>
        <input className="time-travel-scrub" type="range" min={0} max={end} value={tick} aria-label="Tick" disabled={!idle}
          onChange={e => setScrub(Number(e.target.value))}
          onPointerUp={() => { if (scrub !== null) void seek({tick: scrub}); }}
          onKeyUp={() => { if (scrub !== null) void seek({tick: scrub}); }}/>
        <small className="time-travel-legend"><span className="time-travel-key time-travel-key--input"/>inputs<span className="time-travel-key time-travel-key--checkpoint"/>recorded checkpoints<span className="time-travel-key time-travel-key--divergence"/>first divergence</small>
        <div className="time-travel-row">
          <StudioButton size="sm" disabled={!idle} onClick={() => void seek({tick: 0})}>Start</StudioButton>
          {STEPS.map(d => <StudioButton key={d} size="sm" disabled={!idle} onClick={() => void seek({delta: d})}>{d > 0 ? '+' + d : d}</StudioButton>)}
          <StudioButton size="sm" disabled={!idle} onClick={() => void seek({tick: end})}>End</StudioButton>
          <StudioInput className="time-travel-goto" value={goto} placeholder="tick" inputMode="numeric" aria-label="Go to tick" onChange={e => setGoto(e.target.value.replace(/[^0-9]/g, ''))}/>
          <StudioButton size="sm" disabled={!idle || !goto} onClick={() => void seek({tick: Number(goto)})}>Go</StudioButton>
        </div>
        <StudioTabs label="Time Travel views" selected={tab} onChange={setTab}
          items={[{id: 'state', label: 'State'}, {id: 'commands', label: 'Inputs'}, {id: 'compare', label: 'Divergence'}, {id: 'checks', label: 'Restore check'}]}/>
        {tab === 'state' && <StudioSection title={state ? 'State at tick ' + state.tick + ' · ' + state.total + ' sections' : 'State'}>
          <div className="time-travel-row">
            <StudioSelect className="time-travel-select" aria-label="Detail" value={String(detail)} onChange={e => setDetail(e.target.value === '1' ? 1 : 2)}>
              <option value="2">per entity</option><option value="1">systems only</option>
            </StudioSelect>
            <StudioInput className="time-travel-filter" value={filter} placeholder="filter: game.unit, ecs.persistent, entity id" aria-label="Filter sections"
              onChange={e => setFilter(e.target.value)} onKeyDown={e => { if (e.key === 'Enter') void loadState(0); }}/>
            <StudioButton size="sm" disabled={!idle} onClick={() => void loadState(0)}>Apply</StudioButton>
          </div>
          {state && <div className="time-travel-sections">
            {state.sections.map((s, i) => {
              const key = s.section + '#' + (s.id ?? 0) + '#' + i, isOpen = expanded.has(key);
              return <div key={key} className="time-travel-section">
                <button type="button" className="time-travel-section-head" aria-expanded={isOpen}
                  onClick={() => setExpanded(prev => { const n = new Set(prev); if (n.has(key)) n.delete(key); else n.add(key); return n; })}>
                  <span className="time-travel-section-name">{s.section}{s.id !== undefined ? ' #' + s.id.toString(16) : ''}</span>
                  <span className="time-travel-mono">{s.hash.slice(0, 8)}</span><span>{s.valueCount} values</span>
                </button>
                {isOpen && <div className="time-travel-values">
                  {groupValues(s.values).map((g, j) => <div key={j} className="time-travel-component">
                    <span className="time-travel-component-name">{g.component || '—'}</span>
                    <span className="time-travel-mono">{g.values.join('  ')}</span>
                  </div>)}
                  {s.valueCount > s.values.length && <small>{s.valueCount - s.values.length} more values</small>}
                </div>}
              </div>;
            })}
            {state.sections.length < state.total && <StudioButton size="sm" disabled={!idle} onClick={() => void loadState(state.sections.length)}>Load more ({state.total - state.sections.length})</StudioButton>}
          </div>}
          <small>Values are what the simulation hashes for its checksum, in order, grouped by the component the game module names.</small>
        </StudioSection>}
        {tab === 'commands' && <StudioSection title={'Inputs around tick ' + (status.tick ?? 0)}>
          {!commands.length ? <StudioEmptyState title="No inputs within 20 ticks"/> :
            <div className="time-travel-scroll"><table className="time-travel-table"><thead><tr><th>tick</th><th>player</th><th>type</th><th>units</th><th>target</th><th>param</th></tr></thead>
              <tbody>{commands.map((c, i) => <tr key={i} className={c.tick === status.tick ? 'time-travel-first' : ''}>
                <td><button type="button" className="time-travel-link" onClick={() => void seek({tick: c.tick})}>{c.tick}</button></td>
                <td>{c.player}</td><td>{c.type}</td><td>{c.units}</td><td className="time-travel-mono">{c.target !== undefined ? '#' + c.target.toString(16) : ''}</td><td>{c.param ?? ''}</td>
              </tr>)}</tbody></table></div>}
        </StudioSection>}
        {tab === 'compare' && <>
          <StudioSection title="Two replays of one match">
            {!status.compare ? <StudioAlert>Open a second replay of the same match in "Compare with" (a client recording and the server replay, two clients, or two builds).</StudioAlert> :
              <div className="time-travel-row">
                <StudioField label="Check every N ticks"><StudioInput className="time-travel-goto" value={stride} inputMode="numeric" onChange={e => setStride(e.target.value.replace(/[^0-9]/g, ''))}/></StudioField>
                <StudioButton variant="primary" disabled={!idle} onClick={() => void findDivergence()}>Find first divergence</StudioButton>
              </div>}
          </StudioSection>
          <StudioSection title="Another machine (checksum trace)">
            <div className="time-travel-row">
              <StudioInput className="time-travel-filter" value={traceOut} aria-label="Trace to write" onChange={e => setTraceOut(e.target.value)} spellCheck={false}/>
              <StudioButton disabled={!idle} onClick={() => void traceWrite()}>Write this machine's trace</StudioButton>
            </div>
            <div className="time-travel-row">
              <StudioInput className="time-travel-filter" value={tracePath} aria-label="Other machine's trace" onChange={e => setTracePath(e.target.value)} spellCheck={false}/>
              <StudioButton disabled={!idle} onClick={() => void traceCompare()}>Compare with trace</StudioButton>
            </div>
            {traceNote && <small>{traceNote}</small>}
          </StudioSection>
          {divergence && <StudioSection title="Result"><DivergenceView d={divergence} onGo={t => void seek({tick: t})}/></StudioSection>}
        </>}
        {tab === 'checks' && <StudioSection title="Do restores reproduce the straight run?">
          <div className="time-travel-row">
            <StudioSelect className="time-travel-select" aria-label="Restore kind" value={restoreKind} onChange={e => setRestoreKind(e.target.value === 'save' ? 'save' : 'snapshot')}>
              <option value="snapshot">snapshot (rollback, seeking)</option><option value="save">save state round trip</option>
            </StudioSelect>
            <StudioField label="every"><StudioInput className="time-travel-goto" value={every} inputMode="numeric" onChange={e => setEvery(e.target.value.replace(/[^0-9]/g, ''))}/></StudioField>
            <StudioField label="window"><StudioInput className="time-travel-goto" value={windowTicks} inputMode="numeric" onChange={e => setWindowTicks(e.target.value.replace(/[^0-9]/g, ''))}/></StudioField>
            <StudioButton variant="primary" disabled={!idle} onClick={() => void restoreCheck()}>Run check</StudioButton>
          </div>
          {restore && (restore.problem ? <StudioAlert tone="danger">{restore.problem}</StudioAlert> : restore.ok ?
            <StudioAlert tone="success">{restore.restores + ' ' + restore.kind + ' restores reproduce the straight run (' + (restore.checkedTicks ?? 0) + ' ticks compared).'}</StudioAlert> :
            <div className="au-stack"><StudioAlert tone="warning">{'The run restored at tick ' + restore.restoredAt + ' diverges: state kept outside the ' + restore.kind + '.'}</StudioAlert>
              {restore.divergence && <DivergenceView d={restore.divergence} onGo={t => void seek({tick: t})}/>}</div>)}
          <small>A restore that does not reproduce the run breaks rollback, replay seeking or saves; the diff names the state that was not restored.</small>
        </StudioSection>}
      </>}
      {projectPath && connected && !status.open && <StudioEmptyState title="Open a replay"
        description="Record one with aiverse_headless --record, take a lockstep server replay (aiverse_server --replays) or a desync replay from the game's save folder."/>}
    </div>
  </StudioPanel>;
}

export default function TimeTravelPanel({snapshot}:{snapshot:StudioSnapshot|null}) {
  const projectPath = snapshot?.project.path ?? '';
  return <Debugger key={projectPath} projectPath={projectPath}/>;
}
