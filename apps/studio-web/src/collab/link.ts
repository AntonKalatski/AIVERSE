/**
 * COLLAB transport for the browser participant (docs/collab.md, C10): the TypeScript side of
 * engine/collab/Link.{h,cpp} and the participant half of Relay.cpp.
 *
 * Every WebSocket binary message is  nonce (24) || XChaCha20-Poly1305(invite key, nonce, ad, more || part),
 * more = 'M' (more frames follow) or 'E' (end of line). ad binds the direction and the per-connection challenge
 * the host sends first ("collab1|challenge", "collab1|c2h|<c>", "collab1|h2c|<c>"). A frame that fails to
 * open closes the link. Lines longer than 1 MiB travel as several frames.
 *
 * Addresses: ws://host:port (the host's own listener), relay+ws://host:port/<room> (the C8 room relay), and,
 * for pages served over HTTPS, wss://... or relay+wss://host[:port][/prefix]/<room> behind a TLS proxy.
 *
 * GPU-TWIN: exempt — control and I/O (network transport), no bulk numeric work.
 */
import { aeadOpen, aeadSeal, randomBytes } from './xchacha.ts';
import { CollabClient } from './client.ts';

export const INVITE_PREFIX = 'aiverse-collab:1:';
export const FRAME_BYTES = 1 << 20;
export const MAX_LINE_BYTES = 256 << 20;
const CHALLENGE_AD = 'collab1|challenge';
const upAd = (c: string) => 'collab1|c2h|' + c;
const downAd = (c: string) => 'collab1|h2c|' + c;
const enc = new TextEncoder();
const dec = new TextDecoder();

export interface Invite { address: string; key: Uint8Array }

export function parseInvite(text: string): Invite | null {
  const t = text.trim();
  if (!t.startsWith(INVITE_PREFIX)) return null;
  const hash = t.lastIndexOf('#');
  if (hash <= INVITE_PREFIX.length || t.length - hash - 1 !== 64) return null;
  const hex = t.slice(hash + 1);
  if (!/^[0-9a-fA-F]{64}$/.test(hex)) return null;
  const key = Uint8Array.from(hex.match(/../g)!.map(h => parseInt(h, 16)));
  if (key.every(b => b === 0)) return null;
  return { address: t.slice(INVITE_PREFIX.length, hash), key };
}

const validRoom = (r: string) => r.length >= 16 && r.length <= 64 && /^[0-9A-Za-z_-]+$/.test(r);

/** The WebSocket URL to dial and, for relay addresses, the room to join. null when the address is not usable. */
export function dialTarget(address: string): { url: string; room: string } | null {
  const relay = /^relay\+(wss?):\/\/(.+)$/.exec(address);
  if (relay) {
    const rest = relay[2];
    const slash = rest.lastIndexOf('/');
    if (slash <= 0) return null;
    const hostPath = rest.slice(0, slash), room = rest.slice(slash + 1);
    if (!validRoom(room) || hostPath.includes('@')) return null;
    if (relay[1] === 'ws' && hostPath.includes('/')) return null;   // native relay addresses have no path
    return { url: `${relay[1]}://${hostPath}`, room };
  }
  if (/^wss?:\/\/[^@\s]+$/.test(address)) return { url: address, room: '' };
  return null;
}

export function sealFrame(key: Uint8Array, ad: string, more: 'M' | 'E', part: Uint8Array): Uint8Array {
  const nonce = randomBytes(24);
  const plain = new Uint8Array(part.length + 1);
  plain[0] = more.charCodeAt(0);
  plain.set(part, 1);
  const sealed = aeadSeal(key, nonce, enc.encode(ad), plain);
  const out = new Uint8Array(24 + sealed.length);
  out.set(nonce, 0); out.set(sealed, 24);
  return out;
}

export function openFrame(key: Uint8Array, ad: string, frame: Uint8Array): { more: 'M' | 'E'; part: Uint8Array } | null {
  if (frame.length < 24 + 16 + 1) return null;
  const plain = aeadOpen(key, frame.subarray(0, 24), enc.encode(ad), frame.subarray(24));
  if (!plain || !plain.length) return null;
  const more = String.fromCharCode(plain[0]);
  if (more !== 'M' && more !== 'E') return null;
  return { more, part: plain.subarray(1) };
}

/** One line as sealed frames. */
export function lineFrames(key: Uint8Array, ad: string, line: string): Uint8Array[] {
  const bytes = enc.encode(line);
  const out: Uint8Array[] = [];
  let at = 0;
  do {
    const n = Math.min(FRAME_BYTES, bytes.length - at);
    out.push(sealFrame(key, ad, at + n >= bytes.length ? 'E' : 'M', bytes.subarray(at, at + n)));
    at += n;
  } while (at < bytes.length);
  return out;
}

/** Frames back into whole lines; feed() returns null when a frame is tampered, under the wrong key or too long. */
export class LineReader {
  private parts: Uint8Array[] = [];
  private size = 0;
  feed(key: Uint8Array, ad: string, frame: Uint8Array): string[] | null {
    const f = openFrame(key, ad, frame);
    if (!f) return null;
    if (this.size + f.part.length > MAX_LINE_BYTES) return null;
    this.parts.push(f.part.slice());
    this.size += f.part.length;
    if (f.more === 'M') return [];
    const all = new Uint8Array(this.size);
    let at = 0;
    for (const p of this.parts) { all.set(p, at); at += p.length; }
    this.parts = []; this.size = 0;
    return [dec.decode(all)];
  }
}

export type LinkState = 'offline' | 'connecting' | 'joined' | 'stopped';
interface SocketLike {
  binaryType: string;
  readyState: number;
  send(data: Uint8Array | string): void;
  close(): void;
  onopen: ((ev: unknown) => void) | null;
  onmessage: ((ev: { data: unknown }) => void) | null;
  onclose: ((ev: unknown) => void) | null;
  onerror: ((ev: unknown) => void) | null;
}
export type SocketFactory = (url: string) => SocketLike;

/**
 * Participant link: dials the invite address, answers the host's challenge with the client's hello, moves lines
 * both ways and reconnects with backoff (250 ms .. 5 s). Event driven (browser WebSocket), no polling.
 */
export class ParticipantLink {
  state: LinkState = 'offline';
  reconnects = 0;
  error = '';
  onChange: (() => void) | null = null;
  private socket: SocketLike | null = null;
  private challenge = '';
  private reader = new LineReader();
  private backoff = 250;
  private timer: ReturnType<typeof setTimeout> | null = null;
  private readonly invite: Invite;
  private readonly client: CollabClient;
  private readonly factory: SocketFactory;
  private readonly address: string;

  /** `address` overrides the invite's address (e.g. a wss:// relay behind TLS for HTTPS pages). */
  constructor(client: CollabClient, invite: Invite, factory?: SocketFactory, address = '') {
    this.client = client;
    this.invite = invite;
    this.address = address || invite.address;
    this.factory = factory ?? ((url: string) => new WebSocket(url) as unknown as SocketLike);
  }

  start(): void { if (this.state === 'offline' && !this.timer) this.dial(); }

  send(line: string): void {
    if (!line || !this.socket || !this.challenge || this.socket.readyState !== 1) return;
    for (const f of lineFrames(this.invite.key, upAd(this.challenge), line)) this.socket.send(f);
  }

  stop(): void {
    this.state = 'stopped';
    if (this.timer) { clearTimeout(this.timer); this.timer = null; }
    const s = this.socket;
    this.socket = null;
    if (s) { s.onclose = s.onerror = s.onmessage = s.onopen = null; try { s.close(); } catch { /* closed */ } }
    this.client.disconnected();
    this.onChange?.();
  }

  private dial(): void {
    this.timer = null;
    if (this.state === 'stopped') return;
    const target = dialTarget(this.address);
    if (!target) { this.error = 'unsupported address: ' + this.address; this.stop(); return; }
    let s: SocketLike;
    try { s = this.factory(target.url); }
    catch (e) { this.error = e instanceof Error ? e.message : String(e); this.lost(); return; }
    this.socket = s;
    this.state = 'connecting';
    s.binaryType = 'arraybuffer';
    s.onopen = () => { if (target.room) s.send(enc.encode(JSON.stringify({ aiverseRelay: 1, role: 'join', room: target.room }))); };
    s.onmessage = ev => this.receive(ev.data);
    s.onclose = () => { if (this.socket === s) { if (this.state === 'connecting' && !this.error) this.error = 'cannot reach ' + target.url; this.lost(); } };
    s.onerror = () => { /* onclose follows */ };
    this.onChange?.();
  }

  private receive(data: unknown): void {
    const frame = data instanceof ArrayBuffer ? new Uint8Array(data) : ArrayBuffer.isView(data) ? new Uint8Array(data.buffer, data.byteOffset, data.byteLength) : null;
    if (!frame) return;
    if (!this.challenge) {
      const lines = this.reader.feed(this.invite.key, CHALLENGE_AD, frame);
      if (!lines) { this.error = 'the invite key does not match this session'; this.lost(); return; }
      for (const l of lines) {
        let c: { t?: unknown; c?: unknown };
        try { c = JSON.parse(l); } catch { this.lost(); return; }
        if (c.t !== 'challenge' || typeof c.c !== 'string' || c.c.length !== 32) { this.lost(); return; }
        this.challenge = c.c;
        this.send(this.client.helloLine());
      }
      return;
    }
    const lines = this.reader.feed(this.invite.key, downAd(this.challenge), frame);
    if (!lines) { this.error = 'a message from the host failed to open'; this.lost(); return; }
    for (const l of lines) for (const back of this.client.onLine(l)) this.send(back);
    if (this.client.joined && this.state !== 'joined') { this.state = 'joined'; this.backoff = 250; this.error = ''; }
    this.onChange?.();
  }

  private lost(): void {
    if (this.state === 'stopped') return;
    const s = this.socket;
    this.socket = null;
    if (s) { s.onclose = s.onerror = s.onmessage = s.onopen = null; try { s.close(); } catch { /* closed */ } }
    this.challenge = '';
    this.reader = new LineReader();
    this.client.disconnected();
    this.state = 'offline';
    ++this.reconnects;
    this.timer = setTimeout(() => this.dial(), this.backoff);
    this.backoff = Math.min(5000, this.backoff * 2);
    this.onChange?.();
  }
}
