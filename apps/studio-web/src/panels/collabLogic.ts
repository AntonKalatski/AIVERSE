import type { StudioCollabChange, StudioCollabHistoryEntry, StudioCollabPeer, StudioCollabStatus } from '../types';

/** Collaborative session panel logic (docs/collab.md, C5). Pure: tested in tests/collabLogic.test.mjs. */

export const INVITE_PREFIX = 'aiverse-collab:1:';
const PALETTE = ['#4f8cff', '#ff6b5b', '#34c47c', '#f5b83d', '#b06bff', '#20c5d6', '#ff7ac6', '#8bc34a', '#ff9f43', '#5c6bc0', '#26a69a', '#ec407a'];

/** Checks an invite before it goes to the host: `aiverse-collab:1:<address>#<64 hex key>`. */
export function parseInvite(text: string): { ok: true; address: string } | { ok: false; error: string } {
  const t = text.trim();
  if (!t) return { ok: false, error: 'Paste the invite you were given.' };
  if (!t.startsWith(INVITE_PREFIX)) return { ok: false, error: 'This is not an AIVERSE session invite.' };
  const rest = t.slice(INVITE_PREFIX.length);
  const hash = rest.lastIndexOf('#');
  if (hash <= 0) return { ok: false, error: 'The invite has no address.' };
  if (!/^[0-9a-fA-F]{64}$/.test(rest.slice(hash + 1))) return { ok: false, error: 'The invite key is damaged: copy the whole invite again.' };
  const address = rest.slice(0, hash);
  if (address.length > 255 || /\s/.test(address)) return { ok: false, error: 'The invite address is not valid.' };
  return { ok: true, address };
}

/** The invite without its secret key, for display. */
export function maskInvite(invite: string): string {
  const hash = invite.lastIndexOf('#');
  return hash < 0 ? invite : invite.slice(0, hash + 1) + '•'.repeat(8);
}

export function safeColor(color: string | undefined, actor = 0): string {
  return color && /^#[0-9a-fA-F]{6}$/.test(color) ? color : PALETTE[Math.abs(actor) % PALETTE.length];
}

export function initials(name: string): string {
  const words = name.trim().split(/\s+/).filter(Boolean);
  if (!words.length) return '?';
  const letters = words.length === 1 ? Array.from(words[0]).slice(0, 2) : [Array.from(words[0])[0], Array.from(words[1])[0]];
  return letters.join('').toUpperCase();
}

export type CollabLink = { tone: 'neutral' | 'success' | 'warning' | 'danger'; label: string };
export function linkState(status: StudioCollabStatus | null): CollabLink {
  if (!status?.active) return { tone: 'neutral', label: 'Not in a session' };
  if (status.link === 'joined') {
    const others = onlinePeers(status).length;
    const people = others === 1 ? '1 other participant' : `${others} other participants`;
    return { tone: 'success', label: status.hosting ? `Hosting · ${people}` : `Joined · ${people}` };
  }
  if (status.link === 'connecting') return { tone: 'warning', label: 'Connecting…' };
  return { tone: 'danger', label: 'Offline, reconnecting' };
}

export function onlinePeers(status: StudioCollabStatus | null): StudioCollabPeer[] {
  if (!status?.active) return [];
  return (status.peers ?? []).filter(p => p && p.online !== false && p.actor !== status.actor);
}

/** What a participant is doing, for the list: agent status, own status line, then selection. */
export function peerActivity(peer: StudioCollabPeer): string {
  const s = peer.state ?? {};
  if (s.agent?.status) return s.agent.status;
  if (s.status) return s.status;
  const n = s.selection?.length ?? 0;
  if (n === 1) return '1 object selected';
  if (n > 1) return `${n} objects selected`;
  return s.camera ? 'Looking around' : 'Idle';
}

export type SelectionMark = { actor: number; name: string; color: string };
/** Object id -> the participants who have it selected (for Hierarchy dots). */
export function selectionIndex(status: StudioCollabStatus | null): Map<string, SelectionMark[]> {
  const index = new Map<string, SelectionMark[]>();
  for (const peer of onlinePeers(status)) {
    for (const id of peer.state?.selection ?? []) {
      if (typeof id !== 'string' || !id) continue;
      const list = index.get(id) ?? [];
      if (!list.some(m => m.actor === peer.actor)) list.push({ actor: peer.actor, name: peer.name || 'Participant', color: safeColor(peer.color, peer.actor) });
      index.set(id, list);
    }
  }
  return index;
}

/** Who made a change: "You", a participant's name, or an agent name on behalf of someone. */
export function changeAuthor(change: StudioCollabChange, status: StudioCollabStatus | null): { name: string; color: string } {
  const own = change.actor === status?.actor;
  const peer = (status?.peers ?? []).find(p => p.actor === change.actor);
  const person = own ? 'You' : peer?.name || `Participant ${change.actor}`;
  const color = own ? 'var(--au-accent)' : safeColor(peer?.color, change.actor);
  return { name: change.by ? `${change.by} (agent${own ? '' : ' of ' + person})` : person, color };
}

/** Newest first, at most `limit`. */
export function recentChanges(status: StudioCollabStatus | null, limit = 12): StudioCollabChange[] {
  return [...(status?.recent ?? [])].sort((a, b) => b.seq - a.seq).slice(0, limit);
}

export function canFollow(peer: StudioCollabPeer): boolean {
  const c = peer.state?.camera;
  return !!c && Array.isArray(c.pos) && c.pos.length === 3 && Array.isArray(c.target) && c.target.length === 3;
}

/** Files a participant announced they are changing (binary assets are not merged; see docs/collab.md C4). */
export function peerLeases(peer: StudioCollabPeer, limit = 3): string {
  const lease = (peer.state?.lease ?? []).filter(x => typeof x === 'string' && x);
  if (!lease.length) return '';
  const names = lease.slice(0, limit).map(path => path.split('/').pop() || path);
  return 'Editing ' + names.join(', ') + (lease.length > limit ? ` and ${lease.length - limit} more` : '');
}

export function filesSummary(status: StudioCollabStatus | null): string {
  const f = status?.files;
  if (!status?.active || !f) return '';
  const docs = f.shared === 1 ? '1 JSON document' : `${f.shared} JSON documents`;
  return `${docs} under content/ shared` + (f.written ? `, ${f.written} updated from others` : '');
}

/** Unfinished hosted session left by a crash, for the restore prompt ('' when there is none). */
export function recoveryText(status: StudioCollabStatus | null, now = Date.now()): string {
  const r = status?.recovery;
  if (!r || status?.active) return '';
  if (r.error) return `A session journal was found but cannot be restored: ${r.error}`;
  const changes = r.changes === 1 ? '1 change' : `${r.changes ?? 0} changes`;
  return `A session on ${r.map || 'this map'} stopped without leaving (${changes}, last ${ago(r.lastMs, now)}).`;
}

export function ago(ms: number | undefined, now = Date.now()): string {
  if (!ms || !Number.isFinite(ms)) return 'at an unknown time';
  const s = Math.max(0, Math.round((now - ms) / 1000));
  if (s < 60) return 'just now';
  if (s < 3600) return `${Math.round(s / 60)} min ago`;
  if (s < 86400) return `${Math.round(s / 3600)} h ago`;
  return `${Math.round(s / 86400)} d ago`;
}

/** One history row: "Anna · Move tree" or "Claude (agent of Anna) · Agent · entity_create". */
export function historyRow(e: StudioCollabHistoryEntry): string {
  const who = e.by ? `${e.by} (agent of ${e.name || 'participant'})` : (e.name || `Participant ${e.actor}`);
  return `${who} · ${e.label || 'Edit'}`;
}

/** Relay field check before hosting: host[:port], optional ws://; wss and paths are refused natively. */
export function relayError(text: string): string {
  const t = text.trim();
  if (!t) return '';
  if (/^wss:\/\//i.test(t)) return 'Studio connects to the relay without TLS (ws://); frames are end-to-end encrypted anyway.';
  const rest = t.replace(/^ws:\/\//i, '').replace(/\/+$/, '');
  if (!rest || /[\/@\s]/.test(rest) || rest.includes('://')) return 'Use host or host:port, for example relay.example.org:47391.';
  return '';
}
