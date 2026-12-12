import { useEffect, useRef, useState } from 'react';
import type { StudioComputeMode, StudioComputeProfile, StudioComputeTwin, StudioSnapshot } from '../../types';
import { invoke, nativeConnected } from '../../bridge';
import { StudioPanel, StudioSection, StudioButton, StudioBadge, StudioAlert, StudioEmptyState, StudioProgress, StudioSelect, StudioTabs } from '../../ui';
import './ComputeProfilerPanel.css';

// Compute Profiler: where each catalogued algorithm of the local match runs (CPU reference or GPU twin), what it
// costs, how loaded the CPU and GPU frames are, and why the automatic policy switched (engine/compute/ComputeReport.h).
type Tab = 'live' | 'switches' | 'coverage';
type Request = {action:'status'} | {action:'mode';twin:string;mode:StudioComputeMode} | {action:'capture';frames:number} | {action:'stop'};
const ms = (n:number|undefined) => (n ?? 0).toFixed(3) + ' ms';
const us = (n:number|undefined) => ((n ?? 0) * 1000).toFixed(3) + ' µs';
const kb = (n:number|undefined) => ((n ?? 0) / 1024).toFixed(1) + ' KiB';
const MODES: StudioComputeMode[] = ['auto', 'cpu', 'gpu'];
const CAPTURE = 120;

function PathBadge({twin}:{twin:StudioComputeTwin}) {
  if (twin.check === 'exempt') return <StudioBadge>CPU only</StudioBadge>;
  return twin.path === 'gpu' ? <StudioBadge tone="accent">GPU</StudioBadge> : <StudioBadge>CPU</StudioBadge>;
}

function Chart({history}:{history:Array<[number,number,number,number]>}) {
  if (history.length < 2) return null;
  // scale to the 95th percentile so one start-up spike does not flatten the trace (spikes clip at the top)
  const peaks = history.map(h => Math.max(h[0], h[1])).sort((a, b) => a - b);
  const top = Math.max(0.5, peaks[Math.floor((peaks.length - 1) * 0.95)] * 1.2);
  const x = (i:number) => 10 + i * 280 / Math.max(1, history.length - 1);
  const y = (v:number) => 90 - 80 * Math.min(v, top) / top;
  const line = (k:number) => history.map((h, i) => x(i) + ',' + y(h[k])).join(' ');
  return <svg className="compute-profiler-chart" viewBox="0 0 300 100" preserveAspectRatio="none" role="img"
    aria-label="Last frames: CPU frame time, GPU frame time and the compute algorithms' share">
    <polyline points={line(0)} className="compute-profiler-cpu"/>
    <polyline points={line(1)} className="compute-profiler-gpu"/>
    <polyline points={line(2)} className="compute-profiler-compute-cpu"/>
    <polyline points={line(3)} className="compute-profiler-compute-gpu"/>
  </svg>;
}

function Profiler({projectPath}:{projectPath:string}) {
  const [data, setData] = useState<StudioComputeProfile|null>(null), [error, setError] = useState('');
  const [pending, setPending] = useState(false), [tab, setTab] = useState<Tab>('live');
  const generation = useRef(0), lock = useRef(false);
  const connected = nativeConnected();
  async function read(request:Request) {
    if (lock.current || !projectPath || !connected) return;
    lock.current = true; const token = generation.current;
    setPending(true);
    try {
      const result = await invoke('studio.computeProfile', {expectedProject: projectPath, ...request});
      if (token === generation.current) { setData(result); if (request.action !== 'status') setError(''); }
    } catch (e) { if (token === generation.current) setError(e instanceof Error ? e.message : String(e)); }
    finally { if (token === generation.current) { lock.current = false; setPending(false); } }
  }
  useEffect(() => {
    ++generation.current; lock.current = false;
    void read({action: 'status'});
    const timer = window.setInterval(() => void read({action: 'status'}), 750);
    return () => { ++generation.current; lock.current = false; window.clearInterval(timer); };
  }, [projectPath, connected]);

  const d = data?.available ? data : null;
  const twins = data?.twins ?? [];
  const live = twins.filter(t => t.live);
  const control = !!data?.controllable && !pending;
  const capturedFrames = d?.capture.frames ?? 0;
  const last = d?.history.length ? d.history[d.history.length - 1] : null;
  const counts = {total: twins.length, gpu: twins.filter(t => t.check !== 'exempt').length, live: live.length};
  return <StudioPanel title="Compute Profiler" eyebrow="RUNTIME / CPU · GPU" subtitle="Local Game · algorithms with GPU twins"
    actions={<StudioBadge tone={d ? 'accent' : 'neutral'}>{d ? (d.device ? 'GPU device ready' : 'CPU only') : 'Idle'}</StudioBadge>}>
    <div className="au-stack compute-profiler">
      {!projectPath ? <StudioEmptyState title="Open a project"/> : !connected ? <StudioEmptyState title="Native Studio required"/> :
        data && !data.available ? <StudioEmptyState title={data.reason} description="The catalogue below lists every algorithm with a GPU twin."/> :
        !data && !error ? <StudioBadge>Checking local game…</StudioBadge> : null}
      {error && <StudioAlert tone="danger">{error}</StudioAlert>}
      <StudioTabs label="Compute Profiler views" selected={tab} onChange={setTab}
        items={[{id: 'live', label: 'Live'}, {id: 'switches', label: 'Switches'}, {id: 'coverage', label: 'Coverage'}]}/>
      {tab === 'live' && d && <>
        <div className="compute-profiler-summary">
          <div>Compute device <strong>{d.device ?? 'none (CPU only)'}</strong></div>
          <div>CPU frame <strong>{ms(d.load.cpuFrameMs)}</strong></div>
          <div>GPU frame <strong>{d.load.gpuFrameMs > 0 ? ms(d.load.gpuFrameMs) : 'not reported'}</strong></div>
          <div>Algorithms this frame <strong>{last ? ms(last[2]) + ' CPU · ' + ms(last[3]) + ' GPU' : '—'}</strong></div>
        </div>
        <Chart history={d.history}/>
        <small className="compute-profiler-legend">
          <span className="compute-profiler-legend-item"><span className="compute-profiler-key compute-profiler-key--cpu"/>CPU frame</span>
          <span className="compute-profiler-legend-item"><span className="compute-profiler-key compute-profiler-key--gpu"/>GPU frame</span>
          <span className="compute-profiler-legend-item"><span className="compute-profiler-key compute-profiler-key--compute-cpu"/>algorithms on CPU</span>
          <span className="compute-profiler-legend-item"><span className="compute-profiler-key compute-profiler-key--compute-gpu"/>algorithms on GPU</span>
        </small>
        <div className="compute-profiler-actions">
          <label className="compute-profiler-mode">All algorithms
            <StudioSelect className="compute-profiler-select" aria-label="Mode of every algorithm" disabled={!control} defaultValue=""
              onChange={e => { const mode = e.target.value as StudioComputeMode; if (mode) void read({action: 'mode', twin: '*', mode}); e.target.value = ''; }}>
              <option value="">set…</option>{MODES.map(m => <option key={m} value={m}>{m}</option>)}
            </StudioSelect>
          </label>
          <StudioButton variant="primary" disabled={!control || d.capture.active} onClick={() => void read({action: 'capture', frames: CAPTURE})}>Capture {CAPTURE} frames</StudioButton>
          <StudioButton disabled={!control || !d.capture.active} onClick={() => void read({action: 'stop'})}>Stop capture</StudioButton>
        </div>
        {d.capture.target > 0 && <StudioProgress label={'Captured frames ' + capturedFrames + ' / ' + d.capture.target} value={capturedFrames} max={d.capture.target}/>}
        {!data?.controllable && <StudioAlert>Modes and captures need a controllable local match; this view is read-only.</StudioAlert>}
        {!live.length ? <StudioEmptyState title="No algorithm with a GPU twin ran in this match yet" description="See Coverage for the catalogue and the call sites wired so far."/> :
          <StudioSection title="Algorithms in this match">
            <div className="compute-profiler-rows">
              {live.map(t => <div key={t.id} className="compute-profiler-row">
                <div className="compute-profiler-row-head">
                  <span className="compute-profiler-id">{t.id}</span><PathBadge twin={t}/>
                  <StudioBadge tone={t.check === 'bit-exact' ? 'success' : 'warning'}>{t.check}</StudioBadge>
                  <StudioSelect className="compute-profiler-select" aria-label={'Mode of ' + t.id} value={t.mode ?? 'auto'} disabled={!control || t.check === 'exempt' || !t.gpuAvailable && t.mode !== 'gpu'}
                    onChange={e => void read({action: 'mode', twin: t.id, mode: e.target.value as StudioComputeMode})}>
                    {MODES.map(m => <option key={m} value={m}>{m}</option>)}
                  </StudioSelect>
                </div>
                <div className="compute-profiler-row-stats">
                  <span>avg CPU <strong>{ms(t.avgCpuMs)}</strong></span>
                  <span>avg GPU <strong>{ms(t.avgGpuMs)}</strong></span>
                  <span>{t.elements ?? 0} elements</span>
                  <span>per element CPU {us(t.cpuMsPerElement)} · GPU {us(t.gpuMsPerElement)}</span>
                  {!t.gpuAvailable && t.check !== 'exempt' && <span>GPU twin not available on this device</span>}
                </div>
                {t.captured && capturedFrames > 0 && <div className="compute-profiler-row-stats">
                  <span>captured: {t.captured.cpuCalls} CPU / {t.captured.gpuCalls} GPU calls</span>
                  <span>CPU {ms(t.captured.cpuMs / capturedFrames)}/frame</span>
                  <span>GPU host {ms(t.captured.gpuHostMs / capturedFrames)}/frame</span>
                  <span>GPU timeline {t.captured.gpuTimed ? ms(t.captured.gpuMs / capturedFrames) + '/frame' : 'no timestamps'}</span>
                  <span>upload {kb(t.captured.uploadBytes / capturedFrames)} · readback {kb(t.captured.readbackBytes / capturedFrames)} per frame</span>
                </div>}
              </div>)}
            </div>
            <small>Auto keeps the path that gives the shorter frame (max of CPU and GPU frame). Bit-exact twins switch at the next call; others only at safe points. GPU host time includes upload, wait and readback.</small>
          </StudioSection>}
      </>}
      {tab === 'switches' && d && <StudioSection title="Switch log (last 64)">
        {!d.switches.length ? <StudioEmptyState title="No switches yet"/> :
          <div className="compute-profiler-scroll"><table className="compute-profiler-table"><thead><tr><th>frame</th><th>algorithm</th><th>path</th><th>reason</th><th>est. CPU</th><th>est. GPU</th></tr></thead>
            <tbody>{[...d.switches].reverse().map((s, i) => <tr key={i}>
              <td>{s.frame}</td><td>{s.twin}</td><td>{s.from} → {s.to}</td><td>{s.reason}</td><td>{ms(s.cpuMs)}</td><td>{ms(s.gpuMs)}</td>
            </tr>)}</tbody></table></div>}
        <small>Reasons: mode (set by hand), gpu-bound, cpu-bound, faster, probe / probe-done (one-frame measurement of the other path), thermal, gpu-unavailable.</small>
      </StudioSection>}
      {tab === 'coverage' && <StudioSection title={'Catalogue: ' + counts.total + ' algorithms, ' + counts.gpu + ' with GPU twins, ' + counts.live + ' ran in this match'}>
        <div className="compute-profiler-scroll"><table className="compute-profiler-table"><thead><tr><th>algorithm</th><th>check</th><th>this match</th><th>GPU twin at runtime</th></tr></thead>
          <tbody>{twins.map(t => <tr key={t.id}>
            <td title={t.cpu}>{t.id}</td><td>{t.check}</td>
            <td>{t.live ? (t.path === 'gpu' ? 'GPU' : 'CPU') : '—'}</td>
            <td title={t.gpu}>{t.check === 'exempt' ? 'exempt (CPU only)' : t.gpuAvailable ? 'ready on this device' : 'tests and bench only'}</td>
          </tr>)}</tbody></table></div>
        <small>"—": no call in this match. "tests and bench only": the twin exists and is verified, but no runtime call site uses it yet.</small>
      </StudioSection>}
    </div>
  </StudioPanel>;
}

export default function ComputeProfilerPanel({snapshot}:{snapshot:StudioSnapshot|null}) {
  const projectPath = snapshot?.project.path ?? '';
  return <Profiler key={projectPath} projectPath={projectPath}/>;
}
