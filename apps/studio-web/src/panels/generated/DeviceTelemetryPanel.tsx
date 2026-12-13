import { useEffect, useRef, useState } from 'react';
import type { StudioDeviceTelemetry, StudioSnapshot, StudioTelemetryDevice } from '../../types';
import { invoke, nativeConnected } from '../../bridge';
import { StudioPanel, StudioSection, StudioButton, StudioBadge, StudioAlert, StudioEmptyState, StudioInput, StudioSelect, StudioTabs } from '../../ui';
import './DeviceTelemetryPanel.css';

// Device Telemetry: what players' real devices report (opt-in): frame pacing p50/p95 per device, memory peak, heat and
// throttling, crash groups with stacks, versions. Data comes from the project's collection server
// (game.json "telemetry", tools/telemetry/telemetry_server.py); the native host fetches it (StudioTelemetry.h).
type Tab = 'devices' | 'crashes' | 'versions';
type Request = {action:'status'} | {action:'refresh';days:number} | {action:'crash';signature:string} | {action:'connect';server:string;token:string};
const ms = (n:number) => n.toFixed(1) + ' ms';
const pct = (n:number|null|undefined) => n == null ? '—' : (n * 100).toFixed(n > 0 && n < 0.01 ? 2 : 1) + '%';
const fps = (frameMs:number) => frameMs > 0 ? Math.round(1000 / frameMs) + ' fps' : '—';
const ago = (unix:number) => {
  if (!unix) return 'never';
  const s = Math.max(0, Date.now() / 1000 - unix);
  return s < 90 ? Math.round(s) + ' s ago' : s < 5400 ? Math.round(s / 60) + ' min ago' : s < 129600 ? Math.round(s / 3600) + ' h ago' : Math.round(s / 86400) + ' d ago';
};
const DAYS = [1, 7, 30, 90];

function tone(p95:number): 'success'|'warning'|'danger' { return p95 <= 20 ? 'success' : p95 <= 34 ? 'warning' : 'danger'; }

function DeviceRow({d}:{d:StudioTelemetryDevice}) {
  return <div className="device-telemetry-row">
    <div className="device-telemetry-row-head">
      <span className="device-telemetry-name">{d.model || 'unknown'} <small>{d.platform} {d.os.join(', ')}</small></span>
      <StudioBadge tone={tone(d.p95Ms)}>p95 {ms(d.p95Ms)}</StudioBadge>
      {d.crashes > 0 && <StudioBadge tone="danger">{d.crashes} crash{d.crashes === 1 ? '' : 'es'}</StudioBadge>}
      {d.throttledShare > 0 && <StudioBadge tone="warning">throttled {pct(d.throttledShare)}</StudioBadge>}
    </div>
    <div className="device-telemetry-row-stats">
      <span>p50 <strong>{ms(d.p50Ms)}</strong> ({fps(d.p50Ms)})</span>
      <span>frames over 33 ms <strong>{pct(d.slowShare)}</strong></span>
      <span>memory peak <strong>{d.peakMiB ? d.peakMiB.toFixed(0) + ' MiB' : '—'}</strong>{d.ramMiB ? ' of ' + (d.ramMiB / 1024).toFixed(1) + ' GiB' : ''}</span>
      <span>hot (serious+) <strong>{d.thermalKnown ? pct(d.hotShare) : 'no sensor'}</strong></span>
      <span>{d.sessions} session{d.sessions === 1 ? '' : 's'} · {d.playedMin} min</span>
      <span className="device-telemetry-gpu">{d.gpu}</span>
    </div>
  </div>;
}

function Telemetry({projectPath}:{projectPath:string}) {
  const [data, setData] = useState<StudioDeviceTelemetry|null>(null), [error, setError] = useState('');
  const [tab, setTab] = useState<Tab>('devices'), [days, setDays] = useState(30);
  const [server, setServer] = useState(''), [token, setToken] = useState(''), [connectOpen, setConnectOpen] = useState(false);
  const [openCrash, setOpenCrash] = useState('');
  const generation = useRef(0), lock = useRef(false), started = useRef(false);
  const connected = nativeConnected();
  async function call(request:Request) {
    if (!projectPath || !connected) return;
    if (request.action === 'status' && lock.current) return;
    lock.current = true; const token = generation.current;
    try {
      const result = await invoke('studio.deviceTelemetry', {expectedProject: projectPath, ...request});
      if (token === generation.current) { setData(result); setError(''); }
    } catch (e) { if (token === generation.current) setError(e instanceof Error ? e.message : String(e)); }
    finally { if (token === generation.current) lock.current = false; }
  }
  useEffect(() => {
    ++generation.current; lock.current = false; started.current = false;
    void call({action: 'status'});
    return () => { ++generation.current; lock.current = false; };
  }, [projectPath, connected]);
  // first open: fetch once when a server is configured; poll only while a request runs
  useEffect(() => {
    if (data?.configured && !data.summary && !data.fetching && !data.error && !started.current) { started.current = true; void call({action: 'refresh', days}); }
    if (!data?.fetching) return;
    const timer = window.setTimeout(() => void call({action: 'status'}), 500);
    return () => window.clearTimeout(timer);
  }, [data]);

  const s = data?.summary ?? null;
  const t = s?.totals;
  const crash = data?.crash && data.crash.signature === openCrash ? data.crash : null;
  return <StudioPanel title="Device Telemetry" eyebrow="RUNTIME / PLAYERS' DEVICES" subtitle="Opt-in reports: frame pacing, memory, crashes, heat"
    actions={<StudioBadge tone={data?.fetching ? 'accent' : s ? 'success' : 'neutral'}>{data?.fetching ? 'Loading…' : s ? 'Updated ' + ago(data!.fetchedAt) : 'No data'}</StudioBadge>}>
    <div className="au-stack device-telemetry">
      {!projectPath ? <StudioEmptyState title="Open a project"/> : !connected ? <StudioEmptyState title="Native Studio required"/> : null}
      {error && <StudioAlert tone="danger">{error}</StudioAlert>}
      {data?.error && <StudioAlert tone="danger">{data.error}</StudioAlert>}
      {data && !data.configured && <StudioEmptyState title="No telemetry server for this project" description={data.hint}/>}
      {data && <div className="device-telemetry-actions">
        <span className="device-telemetry-server" title="Collection server">{data.server || 'no server'}</span>
        <label className="device-telemetry-days">Period
          <StudioSelect className="device-telemetry-select" aria-label="Period" value={String(days)} onChange={e => setDays(Number(e.target.value))}>
            {DAYS.map(d => <option key={d} value={d}>{d === 1 ? 'last day' : 'last ' + d + ' days'}</option>)}
          </StudioSelect>
        </label>
        <StudioButton variant="primary" disabled={!data.configured || data.fetching} onClick={() => void call({action: 'refresh', days})}>Refresh</StudioButton>
        <StudioButton onClick={() => setConnectOpen(o => !o)}>{connectOpen ? 'Close' : 'Server…'}</StudioButton>
      </div>}
      {connectOpen && <StudioSection title="Server for this Studio session">
        <div className="device-telemetry-connect">
          <StudioInput aria-label="Server URL" placeholder="https://telemetry.example.com" value={server} onChange={e => setServer(e.target.value)}/>
          <StudioInput aria-label="Read token" type="password" placeholder="read token (optional)" value={token} onChange={e => setToken(e.target.value)}/>
          <StudioButton onClick={() => { started.current = false; void call({action: 'connect', server: server.trim(), token}); setConnectOpen(false); }}>Use</StudioButton>
        </div>
        <small>Kept in memory only, never written to the project. Empty URL: back to game.json "telemetry".</small>
      </StudioSection>}
      {t && <div className="device-telemetry-summary">
        <div>Sessions <strong>{t.sessions}</strong></div>
        <div>Devices <strong>{t.devices}</strong></div>
        <div>Crash-free sessions <strong>{pct(t.crashFreeSessions)}</strong></div>
        <div>Frame p50 / p95 <strong>{ms(t.p50Ms)} / {ms(t.p95Ms)}</strong></div>
        <div>Throttled sessions <strong>{t.throttledSessions}</strong></div>
        <div>Crashes <strong>{t.crashes}</strong></div>
      </div>}
      {s && <StudioTabs label="Device Telemetry views" selected={tab} onChange={setTab}
        items={[{id: 'devices', label: 'Devices (' + s.devices.length + ')'}, {id: 'crashes', label: 'Crashes (' + s.crashGroups.length + ')'}, {id: 'versions', label: 'Versions'}]}/>}
      {s && tab === 'devices' && (!s.devices.length ? <StudioEmptyState title="No reports yet" description="Players who opted in send a report every few minutes and when the game goes to the background."/> :
        <StudioSection title="Devices, slowest first">
          <div className="device-telemetry-rows">{s.devices.map(d => <DeviceRow key={d.platform + d.model + d.gpu} d={d}/>)}</div>
          <small>p50 / p95: median over reporting intervals of each interval's frame time percentiles, weighted by frames. Throttled: the OS reported serious heat, or warm with frames 30% slower than the session's best.</small>
        </StudioSection>)}
      {s && tab === 'crashes' && (!s.crashGroups.length ? <StudioEmptyState title="No crashes reported"/> :
        <StudioSection title="Crash groups, most frequent first">
          <div className="device-telemetry-rows">{s.crashGroups.map(g => <div key={g.signature} className="device-telemetry-row">
            <div className="device-telemetry-row-head">
              <span className="device-telemetry-name">{g.name} <small>{g.type}</small></span>
              <StudioBadge tone="danger">{g.count}×</StudioBadge>
              <StudioBadge>{g.sessions} session{g.sessions === 1 ? '' : 's'}</StudioBadge>
              <StudioButton onClick={() => { setOpenCrash(g.signature); void call({action: 'crash', signature: g.signature}); }}>Details</StudioButton>
            </div>
            <div className="device-telemetry-row-stats">
              <span className="device-telemetry-frame">{g.topFrame || 'no frames'}</span>
              {g.message && <span>{g.message}</span>}
              <span>versions {g.versions.join(', ') || '—'}</span><span>{g.devices.join(', ')}</span><span>last {ago(g.lastSeen)}</span>
            </div>
            {openCrash === g.signature && <div className="device-telemetry-crash">
              {!crash ? <small>Loading…</small> : <>
                <ol className="device-telemetry-stack">{crash.frames.map((f, i) => <li key={i}>{f}</li>)}</ol>
                <div className="device-telemetry-row-stats">
                  {crash.devices.map(d => <span key={d.device}>{d.device}: {d.count}</span>)}
                  <span>OS {crash.os.join(', ')}</span><span>builds {crash.builds.join(', ')}</span>
                  {crash.uptimeSec.length > 0 && <span>after {crash.uptimeSec.slice(0, 5).map(u => u + ' s').join(', ')} of play</span>}
                </div>
                <small>Frames are module+offset (file names only, no paths). Symbolize with your own unstripped build: tools/telemetry/symbolize.py.</small>
              </>}
            </div>}
          </div>)}</div>
        </StudioSection>)}
      {s && tab === 'versions' && <StudioSection title="Versions">
        <div className="device-telemetry-scroll"><table className="device-telemetry-table"><thead><tr><th>version</th><th>sessions</th><th>crashes</th><th>frame p95</th></tr></thead>
          <tbody>{s.versions.map(v => <tr key={v.version}><td>{v.version || '—'}</td><td>{v.sessions}</td><td>{v.crashes}</td><td>{ms(v.p95Ms)}</td></tr>)}</tbody></table></div>
      </StudioSection>}
    </div>
  </StudioPanel>;
}

export default function DeviceTelemetryPanel({snapshot}:{snapshot:StudioSnapshot|null}) {
  const projectPath = snapshot?.project.path ?? '';
  return <Telemetry key={projectPath} projectPath={projectPath}/>;
}
