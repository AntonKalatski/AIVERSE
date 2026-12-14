import { useCallback, useEffect, useState } from 'react';
import { CheckCircle2, CircleAlert, Cloud, Download, ExternalLink, KeyRound, LogIn, Rocket, Square, XCircle } from 'lucide-react';
import { invoke } from '../bridge';
import { StudioAlert, StudioBadge, StudioButton, StudioCheckbox, StudioField, StudioInput, StudioLoader, StudioSelect } from '../ui';
import { CLOUD_PLATFORMS, PLATFORM_LABEL, PLATFORM_OUTPUT, SIGNING_FIELDS, STEP_TEXT, canStart, formatSeconds, minutesNote, nextStep,
  runFinished, signingNotes, stateTone, type CloudCheck, type CloudPlatform, type CloudRun, type CloudStatus } from './cloudBuildLogic';

type Props = { project: string; config: string; protect: boolean; disabled: boolean; failed: (message: string) => void };

const message = (e: unknown) => e instanceof Error ? e.message : String(e);
const PLATFORMS_KEY = 'aiverse.studio.cloudBuild.platforms';

/** Cloud build: GitHub Actions in the game's own repository (docs/cloud-build.md). No AIVERSE servers. */
export default function BuildCloud({project, config, protect, disabled, failed}: Props) {
  const op = useCallback(async <T,>(name: string, params: Record<string, unknown> = {}) =>
    (await invoke('studio.op', {op: name, expectedProject: project, params})).result as T, [project]);
  const [check, setCheck] = useState<CloudCheck | null>(null);
  const [checking, setChecking] = useState(false);
  const [busy, setBusy] = useState('');
  const [platforms, setPlatforms] = useState<CloudPlatform[]>(() => {
    try { const v = JSON.parse(localStorage.getItem(PLATFORMS_KEY) || '[]'); if (Array.isArray(v) && v.length) return CLOUD_PLATFORMS.filter(p => v.includes(p)); } catch { /* default */ }
    return ['android', 'ios', 'web'];
  });
  const [testflight, setTestflight] = useState(false);
  const [token, setToken] = useState('');
  const [runs, setRuns] = useState<CloudRun[]>([]);
  const [runId, setRunId] = useState<number | null>(null);
  const [status, setStatus] = useState<CloudStatus | null>(null);
  const [signingFor, setSigningFor] = useState<'android' | 'ios' | 'macos' | 'windows' | ''>('');

  const refresh = useCallback(async () => {
    setChecking(true);
    try {
      const c = await op<CloudCheck>('cloud_build_check');
      setCheck(c);
      if (nextStep(c) === 'ready' || nextStep(c) === 'unpushed') {
        const r = await op<{runs: CloudRun[]}>('cloud_build_runs', {limit: 5});
        setRuns(r.runs);
        setRunId(id => id ?? r.runs[0]?.runId ?? null);
      }
    } catch (e) { failed(message(e)); }
    finally { setChecking(false); }
  }, [op, failed]);
  useEffect(() => { void refresh(); }, [refresh]);

  useEffect(() => {
    if (!runId) { setStatus(null); return; }
    let alive = true;
    let timer: ReturnType<typeof setTimeout> | undefined;
    const poll = async () => {
      try {
        const s = await op<CloudStatus>('cloud_build_status', {runId});
        if (!alive) return;
        setStatus(s);
        if (!runFinished(s)) timer = setTimeout(() => void poll(), 10_000);
      } catch (e) { if (alive) failed(message(e)); }
    };
    void poll();
    return () => { alive = false; if (timer) clearTimeout(timer); };
  }, [runId, op, failed]);

  const act = async (label: string, fn: () => Promise<unknown>, after = true) => {
    setBusy(label);
    try { await fn(); if (after) await refresh(); }
    catch (e) { failed(message(e)); }
    finally { setBusy(''); }
  };
  const toggle = (p: CloudPlatform, on: boolean) => {
    const next = CLOUD_PLATFORMS.filter(x => x === p ? on : platforms.includes(x));
    setPlatforms(next);
    try { localStorage.setItem(PLATFORMS_KEY, JSON.stringify(next)); } catch { /* not kept */ }
  };
  const step = nextStep(check);
  const blocked = canStart(check, platforms, config, protect);
  const notes = signingNotes(check?.signing, platforms);
  const locked = disabled || !!busy;

  return <details className="build__card build__cloud" open>
    <summary>
      <Cloud size={13}/> Cloud build
      {checking ? <StudioLoader size={13}/> : <StudioBadge tone={step === 'ready' ? 'success' : 'warning'}>{step === 'ready' ? 'Ready' : 'Setup'}</StudioBadge>}
    </summary>
    <p className="build__note">Builds iOS, Android, Windows, macOS, Linux and web on GitHub Actions in your game's own repository: no Mac,
      Xcode or Android SDK on this computer, and no AIVERSE servers. {minutesNote(check, platforms)}</p>

    {step !== 'ready' && <ol className="build__cloud-steps" aria-label="Cloud build setup">
      {(['install-gh', 'login', 'repository', 'workflow', 'push'] as const).map(s => {
        const order = ['install-gh', 'login', 'repository', 'workflow', 'push', 'unpushed', 'ready'];
        const done = order.indexOf(step) > order.indexOf(s);
        const current = step === s;
        return <li key={s} className={done ? 'is-done' : current ? 'is-current' : ''}>
          {done ? <CheckCircle2 size={13}/> : current ? <CircleAlert size={13}/> : <span className="build__cloud-dot"/>}
          <span>{STEP_TEXT[s]}</span>
          {current && s === 'install-gh' && <StudioButton size="sm" disabled={locked} loading={busy === s}
            onClick={() => void act(s, () => op('cloud_build_install_gh'), false)}>Install GitHub CLI</StudioButton>}
          {current && s === 'login' && <div className="au-row">
            <StudioButton size="sm" disabled={locked} loading={busy === s} onClick={() => void act(s, () => op('cloud_build_login'), false)}>
              <LogIn size={13}/>Sign in with browser</StudioButton>
            <StudioInput aria-label="GitHub token (optional)" type="password" placeholder="or paste a token" value={token}
              onChange={e => setToken(e.target.value)}/>
            <StudioButton size="sm" disabled={locked || !token} onClick={() => void act(s, async () => { await op('cloud_build_login', {token}); setToken(''); })}>
              Use token</StudioButton>
          </div>}
          {current && s === 'workflow' && <StudioButton size="sm" variant="primary" disabled={locked} loading={busy === s}
            onClick={() => void act(s, () => op('cloud_build_setup'))}>Add workflow file</StudioButton>}
          {current && s === 'push' && <StudioButton size="sm" variant="primary" disabled={locked} loading={busy === s}
            onClick={() => void act(s, () => op('cloud_build_push'))}>Commit and push the workflow file</StudioButton>}
        </li>;
      })}
    </ol>}
    {step === 'unpushed' && <StudioAlert tone="warning">{STEP_TEXT.unpushed}</StudioAlert>}
    {check?.warnings?.map(w => <StudioAlert key={w} tone="warning">{w}</StudioAlert>)}
    {check?.repository && <p className="build__out">Repository: <a href={check.repository.url} target="_blank" rel="noreferrer">{check.repository.name}</a>
      {check.git?.branch && <> · branch {check.git.branch}</>}{check.login && <> · signed in as {check.login}</>}</p>}

    <fieldset className="build__cloud-platforms" disabled={locked} aria-label="Cloud build platforms">
      {CLOUD_PLATFORMS.map(p => <StudioCheckbox key={p} label={PLATFORM_LABEL[p]} title={PLATFORM_OUTPUT[p]}
        checked={platforms.includes(p)} onChange={e => toggle(p, e.currentTarget.checked)}/>)}
    </fieldset>
    {notes.length > 0 && <ul className="build__cloud-signing" aria-label="Signing">
      {notes.map(n => <li key={n.platform} className={n.signed ? 'is-done' : ''}>
        {n.signed ? <CheckCircle2 size={13}/> : <KeyRound size={13}/>}<b>{PLATFORM_LABEL[n.platform]}</b><span>{n.text}</span>
        {!n.signed && step === 'ready' && <StudioButton size="sm" disabled={locked}
          onClick={() => setSigningFor(n.platform as typeof signingFor)}>Set up signing</StudioButton>}
      </li>)}
    </ul>}
    {signingFor && <SigningForm platform={signingFor} op={op} close={() => { setSigningFor(''); void refresh(); }} failed={failed}/>}
    {platforms.includes('ios') && check?.signing?.ios?.signed && <StudioCheckbox label="Upload the iOS build to TestFlight" checked={testflight}
      onChange={e => setTestflight(e.currentTarget.checked)}/>}
    <div className="build__actions">
      <StudioButton variant="primary" disabled={locked || !!blocked} title={blocked ?? undefined} loading={busy === 'start'}
        onClick={() => void act('start', async () => {
          const r = await op<{runId: number | null}>('cloud_build_start', {platforms, config, protect, testflight});
          if (r.runId) setRunId(r.runId);
        })}><Rocket size={14}/>Build in the cloud · {config}{protect ? ' · protected' : ''}</StudioButton>
    </div>

    {status && <section className="build__cloud-run" aria-label="Cloud build run">
      <div className="build__cloud-runhead">
        <b>{runFinished(status) ? (status.conclusion === 'success' ? 'Cloud build finished' : 'Cloud build ' + (status.conclusion ?? 'ended')) : 'Building in the cloud…'}</b>
        {runs.length > 1 && <StudioSelect aria-label="Cloud build run" value={String(runId ?? '')} onChange={e => setRunId(Number(e.target.value))}>
          {runs.map(r => <option key={r.runId} value={r.runId}>{[`#${r.runId}`, r.conclusion ?? r.status, (r.platforms ?? []).join(', ')].filter(Boolean).join(' · ')}</option>)}
        </StudioSelect>}
        <a href={status.url} target="_blank" rel="noreferrer" className="build__cloud-link"><ExternalLink size={12}/>GitHub</a>
      </div>
      <ul className="build__cloud-jobs">
        {(Object.entries(status.platforms) as [CloudPlatform, NonNullable<CloudStatus['platforms'][CloudPlatform]>][]).map(([p, s]) =>
          <li key={p} className={'is-' + s.state}>
            {s.state === 'success' ? <CheckCircle2 size={13}/> : s.state === 'failure' ? <XCircle size={13}/> :
              s.state === 'running' ? <StudioLoader size={13}/> : <span className="build__cloud-dot"/>}
            <b>{PLATFORM_LABEL[p]}</b>
            <StudioBadge tone={stateTone(s.state)}>{s.state}</StudioBadge>
            {s.state === 'running' && <progress max={1} value={s.progress} aria-label={PLATFORM_LABEL[p] + ' progress'}/>}
            <small>{[s.step, s.seconds ? formatSeconds(s.seconds) : ''].filter(Boolean).join(' · ')}</small>
            {s.warnings?.map(w => <small key={w} className="build__cloud-warn">{w}</small>)}
            {s.errors?.map(w => <small key={w} className="build__cloud-err">{w}</small>)}
          </li>)}
      </ul>
      {runFinished(status) && <p className="build__note">Runner time: {status.minutes.linux} min Linux, {status.minutes.windows} min Windows, {status.minutes.macos} min macOS
        {check?.repository?.private ? ` · about ${status.billedMinutesIfPrivate} quota minutes` : ' · free on a public repository'}</p>}
      <div className="au-row">
        {!runFinished(status) && <StudioButton size="sm" disabled={locked} onClick={() => void act('cancel', () => op('cloud_build_cancel', {runId: status.runId}), false)}>
          <Square size={13}/>Cancel</StudioButton>}
        {runFinished(status) && status.artifacts.some(a => !a.expired) && <StudioButton size="sm" variant="primary" disabled={locked}
          onClick={() => void act('download', () => op('cloud_build_download', {runId: status.runId}), false)}>
          <Download size={13}/>{status.downloaded ? 'Download again' : 'Download builds'} ({(status.artifacts.reduce((n, a) => n + a.bytes, 0) / 1048576).toFixed(0)} MB)</StudioButton>}
      </div>
      {status.downloaded && <p className="build__out">Saved to Builds/cloud/{status.runId}/</p>}
    </section>}
  </details>;
}

function SigningForm({platform, op, close, failed}: {
  platform: 'android' | 'ios' | 'macos' | 'windows';
  op: <T>(name: string, params?: Record<string, unknown>) => Promise<T>; close: () => void; failed: (m: string) => void;
}) {
  const [values, setValues] = useState<Record<string, string>>({});
  const [working, setWorking] = useState(false);
  const save = async () => {
    setWorking(true);
    try {
      if (platform === 'android') await op('cloud_build_android_keystore', {alias: values.alias || 'release', password: values.password ?? ''});
      else for (const f of SIGNING_FIELDS[platform]) {
        const v = (values[f.name] ?? '').trim();
        if (v) await op('cloud_build_secret_set', f.kind === 'file' ? {name: f.name, file: v} : {name: f.name, value: v});
      }
      close();
    } catch (e) { failed(message(e)); }
    finally { setWorking(false); }
  };
  const set = (k: string, v: string) => setValues(prev => ({...prev, [k]: v}));
  return <fieldset className="build__cloud-form" disabled={working} aria-label={'Signing for ' + PLATFORM_LABEL[platform]}>
    {platform === 'android' ? <>
      <p className="build__note">Creates a new release keystore (kept in ~/.aiverse/keystores) and stores it in the repository's secrets.
        Back it up: Google Play accepts updates only signed with the same key.</p>
      <StudioField label="Key alias" htmlFor="cloud-ks-alias"><StudioInput id="cloud-ks-alias" placeholder="release" value={values.alias ?? ''} onChange={e => set('alias', e.target.value)}/></StudioField>
      <StudioField label="Password (6+ characters)" htmlFor="cloud-ks-pass"><StudioInput id="cloud-ks-pass" type="password" value={values.password ?? ''} onChange={e => set('password', e.target.value)}/></StudioField>
    </> : <>
      <p className="build__note">{platform === 'ios' ? 'Needs an Apple Developer account and an App Store Connect API key (Users and Access → Integrations), not a Mac.'
        : platform === 'macos' ? 'A Developer ID Application certificate exported as .p12; notarization also uses the App Store Connect key.'
        : 'An Authenticode code signing certificate exported as .pfx.'} Values go straight to GitHub's encrypted secrets and are never shown again.</p>
      {SIGNING_FIELDS[platform].map(f => <StudioField key={f.name} label={f.label} htmlFor={'cloud-' + f.name}>
        <StudioInput id={'cloud-' + f.name} type={f.kind === 'secret' ? 'password' : 'text'} value={values[f.name] ?? ''} onChange={e => set(f.name, e.target.value)}/>
      </StudioField>)}
    </>}
    <div className="au-row">
      <StudioButton size="sm" variant="primary" loading={working} onClick={() => void save()}>Save to repository secrets</StudioButton>
      <StudioButton size="sm" onClick={close}>Close</StudioButton>
    </div>
  </fieldset>;
}
