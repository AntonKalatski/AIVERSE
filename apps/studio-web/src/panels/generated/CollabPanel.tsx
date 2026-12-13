import { useCallback, useEffect, useState } from 'react';
import { Copy, Eye, History, LogOut, RotateCcw, Trash2, Radio, Redo2, Undo2, UserPlus, Users, Video, VideoOff } from 'lucide-react';
import type { StudioCollabHistoryEntry, StudioCollabPeer, StudioCollabStatus, StudioSnapshot } from '../../types';
import { invoke, nativeConnected, onNativeEvent } from '../../bridge';
import { copyText } from '../../clipboard';
import {
  StudioPanel, StudioSection, StudioBadge, StudioAlert, StudioEmptyState, StudioButton, StudioField,
  StudioInput, StudioTextarea, StudioCheckbox
} from '../../ui';
import { webAddressError } from '../../collab/webAddress';
import { ago, canFollow, relayError, changeAuthor, filesSummary, historyRow, peerLeases, recoveryText, initials, linkState, maskInvite, onlinePeers, parseInvite, peerActivity, recentChanges, safeColor } from '../collabLogic';
import './CollabPanel.css';

const NAME_KEY = 'aiverse.studio.collab.name';
const RELAY_KEY = 'aiverse.studio.collab.relay';
const readRelay = () => { try { return localStorage.getItem(RELAY_KEY) ?? ''; } catch { return ''; } };
const readName = () => { try { return localStorage.getItem(NAME_KEY) ?? ''; } catch { return ''; } };

function Avatar({ name, color }: { name: string; color: string }) {
  return <span className="collab-avatar" style={{ background: color }} aria-hidden="true">{initials(name)}</span>;
}

/** Collaborative session (docs/collab.md, C5): host or join, invite, participants, follow a camera, own undo,
 *  changes with authors. In the desktop Studio all state lives in the native MapCollabSession; in a browser
 *  (C10) studio.collab* reach the browser's own participant (src/collab/webSession.ts), which can only join. */
export default function CollabPanel({ snapshot }: { snapshot: StudioSnapshot | null }) {
  const [status, setStatus] = useState<StudioCollabStatus | null>(null);
  const [name, setName] = useState(readName);
  const [invite, setInvite] = useState('');
  const [address, setAddress] = useState('');
  const [localOnly, setLocalOnly] = useState(false);
  const [overInternet, setOverInternet] = useState(() => readRelay() !== '');
  const [relay, setRelay] = useState(readRelay);
  const [following, setFollowing] = useState(0);
  const [history, setHistory] = useState<StudioCollabHistoryEntry[] | null>(null);
  const [busy, setBusy] = useState(false), [error, setError] = useState(''), [note, setNote] = useState('');
  const native = nativeConnected();
  const projectLoaded = Boolean(snapshot?.project.path);

  const reload = useCallback(async () => {
    try { setStatus(await invoke('studio.collabStatus', {})); }
    catch (e) { setError(String(e instanceof Error ? e.message : e)); }
  }, []);
  useEffect(() => { void reload(); }, [reload, snapshot?.project.path]);
  useEffect(() => onNativeEvent(event => { if (event === 'collab.changed' || event === 'document.changed') void reload(); }), [reload]);
  useEffect(() => { if (following && !onlinePeers(status).some(p => p.actor === following)) setFollowing(0); }, [status, following]);

  const run = async (body: () => Promise<StudioCollabStatus | void>) => {
    setBusy(true); setError(''); setNote('');
    try { const next = await body(); if (next) setStatus(next); else await reload(); }
    catch (e) { setError(String(e instanceof Error ? e.message : e)); }
    finally { setBusy(false); }
  };
  const identity = () => {
    const trimmed = name.trim().slice(0, 64);
    try { localStorage.setItem(NAME_KEY, trimmed); } catch { /* private mode */ }
    return { name: trimmed || 'Studio', kind: 'human' as const };
  };
  const hostParams = () => {
    const r = overInternet ? relay.trim() : '';
    try { localStorage.setItem(RELAY_KEY, r); } catch { /* private mode */ }
    return { ...identity(), loopbackOnly: !r && localOnly, relay: r };
  };
  const host = () => run(() => invoke('studio.collabHost', hostParams()));
  const restore = () => run(() => invoke('studio.collabHost', { ...hostParams(), recover: true }));
  const relayProblem = overInternet ? (relay.trim() ? relayError(relay) : 'Enter the address of your relay.') : '';
  const discard = () => run(() => invoke('studio.collabDiscardRecovery', {}));
  const loadHistory = () => run(async () => { setHistory((await invoke('studio.collabHistory', { limit: 200 })).entries); });
  const parsed = parseInvite(invite);
  const join = () => run(async () => {
    const s = await invoke('studio.collabJoin', { ...identity(), invite: invite.trim(), ...(!native && address.trim() ? { address: address.trim() } : {}) });
    setInvite(''); return s;
  });
  const leave = () => run(async () => { setFollowing(0); return invoke('studio.collabLeave', {}); });
  const step = (redo: boolean) => run(async () => { await invoke(redo ? 'studio.redo' : 'studio.undo', {}); });
  const view = (peer: StudioCollabPeer, mode: 'once' | 'follow' | 'stop') => run(async () => {
    const r = await invoke('studio.collabFollow', { actor: mode === 'stop' ? 0 : peer.actor, mode });
    setFollowing(r.following);
  });
  const copyInvite = async () => {
    if (!status?.invite) return;
    setNote(await copyText(status.invite) ? 'Invite copied. Send it only to the people who should join: it carries the session key.' : 'Copy failed; select the invite and copy it manually.');
  };

  const link = linkState(status);
  const peers = onlinePeers(status);
  const changes = recentChanges(status);
  const active = !!status?.active;

  return <StudioPanel className="studio-panel-collab" title="Collaboration" eyebrow="SCENE / SESSION"
    subtitle={snapshot?.project.name ?? 'No project open'}
    actions={<StudioBadge tone={link.tone}>{link.label}</StudioBadge>}>
    <div className="au-stack">
      {error && <StudioAlert tone="danger" title="Session error">{error}</StudioAlert>}
      {active && status?.error && !error && <StudioAlert tone="warning" title="Last session problem">{status.error}</StudioAlert>}
      {note && <StudioAlert tone="success" title="Invite">{note}</StudioAlert>}
      {!projectLoaded ? <StudioEmptyState icon={<Users size={22}/>} title="No project"
          description="Open a project first. People who join must open the same project."/> :
       !active ? <>
        {native && recoveryText(status) && <StudioAlert tone="warning" title="Unfinished session">
          {recoveryText(status)}
          {!status?.recovery?.error && <> Restoring brings back the map and shared files as of the last accepted change and
            starts hosting again; people join with the new invite.</>}
          <div className="collab-actions">
            {!status?.recovery?.error && <StudioButton size="sm" variant="primary" disabled={busy} onClick={() => void restore()}>
              <RotateCcw size={13}/> Restore and host</StudioButton>}
            <StudioButton size="sm" variant="ghost" disabled={busy} onClick={() => void discard()}><Trash2 size={13}/> Discard</StudioButton>
          </div>
        </StudioAlert>}
        <StudioSection title="You">
          <StudioField label="Your name" htmlFor="collab-name" hint="Shown to the others next to your cursor, selection and changes">
            <StudioInput id="collab-name" maxLength={64} value={name} placeholder="Studio" onChange={e => setName(e.currentTarget.value)}/>
          </StudioField>
        </StudioSection>
        {!native && <StudioAlert tone="neutral" title="Browser Studio">
          This browser can join a session that a desktop Studio hosts: you see and edit the shared map in Hierarchy and
          Inspector, with your own undo. Hosting, the Scene view and project files need the desktop Studio.</StudioAlert>}
        {native && <StudioSection title="Host this scene">
          <p className="collab-hint">Everyone edits this map at the same time. Edits merge; each person undoes only their own.</p>
          <StudioCheckbox label="Over the internet, through my relay" checked={overInternet} onChange={e => setOverInternet(e.currentTarget.checked)}/>
          {overInternet ? <StudioField label="Relay address" htmlFor="collab-relay" error={relay.trim() ? relayError(relay) || undefined : undefined}
            hint="Run aiverse_collab_relay on a machine everyone can reach (your server or a forwarded port). It only forwards encrypted frames.">
            <StudioInput id="collab-relay" spellCheck={false} value={relay} placeholder="relay.example.org:47391" onChange={e => setRelay(e.currentTarget.value)}/>
          </StudioField> :
          <StudioCheckbox label="Only this computer (test with a second Studio)" checked={localOnly} onChange={e => setLocalOnly(e.currentTarget.checked)}/>}
          <StudioButton variant="primary" disabled={busy || !!relayProblem} loading={busy} onClick={() => void host()}><Radio size={14}/> Start session</StudioButton>
        </StudioSection>}
        <StudioSection title="Join a session">
          <StudioField label="Invite" htmlFor="collab-invite" error={invite && !parsed.ok ? parsed.error : undefined}
            hint="Your map is replaced by the session map while you are in it">
            <StudioTextarea id="collab-invite" rows={2} spellCheck={false} value={invite} placeholder="aiverse-collab:1:…"
              onChange={e => setInvite(e.currentTarget.value)}/>
          </StudioField>
          {!native && <StudioField label="Address (optional)" htmlFor="collab-address" error={address.trim() ? webAddressError(address) || undefined : undefined}
            hint="On an HTTPS page the browser needs a TLS relay: relay+wss://relay.example.org/<room>. Leave empty to use the invite's address.">
            <StudioInput id="collab-address" spellCheck={false} value={address} placeholder="relay+wss://…" onChange={e => setAddress(e.currentTarget.value)}/>
          </StudioField>}
          <StudioButton disabled={busy || !parsed.ok || (!native && !!address.trim() && !!webAddressError(address))} onClick={() => void join()}><UserPlus size={14}/> Join</StudioButton>
        </StudioSection>
       </> : <>
        {status?.hosting && status.invite && <StudioSection title="Invite">
          <code className="collab-invite" title="The key is hidden; Copy copies the whole invite">{maskInvite(status.invite)}</code>
          <div className="collab-actions">
            <StudioButton size="sm" onClick={() => void copyInvite()}><Copy size={13}/> Copy invite</StudioButton>
            {status.relay ? <StudioBadge tone={status.relay.registered ? 'success' : 'warning'}>
              {status.relay.registered ? 'Relay connected' : 'Connecting to relay…'}</StudioBadge> :
              <span className="collab-muted">{status.address}</span>}
          </div>
          {status.relay?.error && !status.relay.registered && <StudioAlert tone="warning" title="Relay">{status.relay.error}</StudioAlert>}
        </StudioSection>}
        <StudioSection title={`Participants (${peers.length + 1})`}>
          <ul className="collab-people">
            <li className="collab-person">
              <Avatar name={name.trim() || 'Studio'} color={safeColor(undefined, status?.actor ?? 0)}/>
              <div className="collab-person-text"><strong>You</strong><span className="collab-muted">
                {status?.pending ? `${status.pending} change(s) on the way` : 'Up to date'}</span></div>
            </li>
            {peers.map(peer => <li key={peer.actor} className="collab-person">
              <Avatar name={peer.name || '?'} color={safeColor(peer.color, peer.actor)}/>
              <div className="collab-person-text">
                <strong>{peer.name || `Participant ${peer.actor}`} {peer.kind === 'agent' && <StudioBadge tone="accent">Agent</StudioBadge>}</strong>
                <span className="collab-muted">{peerActivity(peer)}</span>
                {peerLeases(peer) && <span className="collab-lease">{peerLeases(peer)}</span>}
              </div>
              {native && <div className="collab-person-actions">
                <StudioButton size="sm" variant="ghost" disabled={busy || !canFollow(peer)} title="Move your Scene camera to their view"
                  onClick={() => void view(peer, 'once')}><Eye size={13}/> View</StudioButton>
                {following === peer.actor ?
                  <StudioButton size="sm" variant="ghost" disabled={busy} onClick={() => void view(peer, 'stop')}><VideoOff size={13}/> Stop</StudioButton> :
                  <StudioButton size="sm" variant="ghost" disabled={busy || !canFollow(peer)} title="Keep your camera on their view"
                    onClick={() => void view(peer, 'follow')}><Video size={13}/> Follow</StudioButton>}
              </div>}
            </li>)}
          </ul>
          {!peers.length && <p className="collab-hint">Nobody else is here yet. Their selections and cameras appear in Scene in their colour.</p>}
        </StudioSection>
        <StudioSection title="Your changes">
          <div className="collab-actions">
            <StudioButton size="sm" disabled={busy || !status?.canUndo} title={status?.undoLabel ? 'Undo ' + status.undoLabel : 'Undo your last change'}
              onClick={() => void step(false)}><Undo2 size={13}/> Undo{status?.undoLabel ? ` ${status.undoLabel}` : ''}</StudioButton>
            <StudioButton size="sm" disabled={busy || !status?.canRedo} onClick={() => void step(true)}><Redo2 size={13}/> Redo</StudioButton>
          </div>
          <p className="collab-hint">Undo reverts only your own edits; fields someone changed after you stay as they are.</p>
        </StudioSection>
        {status?.files && <StudioSection title="Project files">
          <p className="collab-hint">{filesSummary(status)}. Materials, graphs and other JSON assets merge field by field;
            models, textures and audio are not sent: agree who changes them.</p>
          {status.files.backedUp > 0 && <p className="collab-hint">{status.files.backedUp} local file(s) replaced or removed by
            the session were kept in {status.files.backupFolder ?? 'the project backup folder'}.</p>}
          {status.files.error && <StudioAlert tone="warning" title="File sync">{status.files.error}</StudioAlert>}
        </StudioSection>}
        <StudioSection title="Recent changes">
          {changes.length ? <ol className="collab-changes">
            {changes.map(c => { const who = changeAuthor(c, status); return <li key={c.seq}>
              <span className="collab-dot" style={{ background: who.color }} aria-hidden="true"/>
              <span className="collab-change-who">{who.name}</span>
              <span className="collab-change-what">{c.label || 'Edit'}</span>
            </li>; })}
          </ol> : <p className="collab-hint">No changes yet.</p>}
          <StudioButton size="sm" variant="ghost" disabled={busy} onClick={() => void loadHistory()}><History size={13}/>
            {history ? 'Refresh full history' : 'Show full history'}</StudioButton>
          {history && (history.length ? <ol className="collab-history">
            {history.map(e => <li key={e.seq}><span className="collab-muted">{ago(e.time)}</span> {historyRow(e)}</li>)}
          </ol> : <p className="collab-hint">No history yet.</p>)}
        </StudioSection>
        <StudioButton variant="ghost" disabled={busy} onClick={() => void leave()}><LogOut size={14}/> Leave session</StudioButton>
       </>}
    </div>
  </StudioPanel>;
}
