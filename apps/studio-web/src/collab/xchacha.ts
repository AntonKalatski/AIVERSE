/**
 * XChaCha20-Poly1305 (IETF draft construction, the same bytes as Monocypher's crypto_aead_lock and libsodium's
 * crypto_aead_xchacha20poly1305_ietf) for the browser participant of a COLLAB session (docs/collab.md, C10).
 * WebCrypto has no ChaCha20, so this is a small portable implementation. Sealed = ciphertext || 16-byte tag.
 *
 * GPU-TWIN: exempt — control and I/O (transport encryption of session messages), no bulk numeric work.
 */

const rotl = (x: number, n: number): number => (x << n) | (x >>> (32 - n));
const load32 = (b: Uint8Array, i: number): number => (b[i] | (b[i + 1] << 8) | (b[i + 2] << 16) | (b[i + 3] << 24)) >>> 0;
const store32 = (b: Uint8Array, i: number, v: number): void => {
  b[i] = v & 0xff; b[i + 1] = (v >>> 8) & 0xff; b[i + 2] = (v >>> 16) & 0xff; b[i + 3] = (v >>> 24) & 0xff;
};
const SIGMA = [0x61707865, 0x3320646e, 0x79622d32, 0x6b206574];

function rounds(x: Uint32Array): void {
  const qr = (a: number, b: number, c: number, d: number) => {
    x[a] = (x[a] + x[b]) >>> 0; x[d] = rotl(x[d] ^ x[a], 16) >>> 0;
    x[c] = (x[c] + x[d]) >>> 0; x[b] = rotl(x[b] ^ x[c], 12) >>> 0;
    x[a] = (x[a] + x[b]) >>> 0; x[d] = rotl(x[d] ^ x[a], 8) >>> 0;
    x[c] = (x[c] + x[d]) >>> 0; x[b] = rotl(x[b] ^ x[c], 7) >>> 0;
  };
  for (let i = 0; i < 10; ++i) {
    qr(0, 4, 8, 12); qr(1, 5, 9, 13); qr(2, 6, 10, 14); qr(3, 7, 11, 15);
    qr(0, 5, 10, 15); qr(1, 6, 11, 12); qr(2, 7, 8, 13); qr(3, 4, 9, 14);
  }
}

/** HChaCha20: 32-byte subkey from a key and the first 16 nonce bytes. */
export function hchacha20(key: Uint8Array, nonce16: Uint8Array): Uint8Array {
  const x = new Uint32Array(16);
  x.set(SIGMA, 0);
  for (let i = 0; i < 8; ++i) x[4 + i] = load32(key, 4 * i);
  for (let i = 0; i < 4; ++i) x[12 + i] = load32(nonce16, 4 * i);
  rounds(x);
  const out = new Uint8Array(32);
  for (let i = 0; i < 4; ++i) store32(out, 4 * i, x[i]);
  for (let i = 0; i < 4; ++i) store32(out, 16 + 4 * i, x[12 + i]);
  return out;
}

/** ChaCha20 (DJB layout: 64-bit block counter, 8-byte nonce) XOR of `input` starting at block `counter`. */
export function chacha20(key: Uint8Array, nonce8: Uint8Array, counter: number, input: Uint8Array): Uint8Array {
  const out = new Uint8Array(input.length);
  const s = new Uint32Array(16), x = new Uint32Array(16), block = new Uint8Array(64);
  s.set(SIGMA, 0);
  for (let i = 0; i < 8; ++i) s[4 + i] = load32(key, 4 * i);
  s[14] = load32(nonce8, 0); s[15] = load32(nonce8, 4);
  for (let at = 0, ctr = counter; at < input.length; at += 64, ++ctr) {
    s[12] = ctr >>> 0; s[13] = Math.floor(ctr / 0x100000000) >>> 0;
    x.set(s);
    rounds(x);
    for (let i = 0; i < 16; ++i) store32(block, 4 * i, (x[i] + s[i]) >>> 0);
    const n = Math.min(64, input.length - at);
    for (let i = 0; i < n; ++i) out[at + i] = input[at + i] ^ block[i];
  }
  return out;
}

/** Poly1305 one-time authenticator. BigInt arithmetic: exact, and fast enough for session messages. */
export function poly1305(key: Uint8Array, msg: Uint8Array): Uint8Array {
  const le = (b: Uint8Array): bigint => { let v = 0n; for (let i = b.length - 1; i >= 0; --i) v = (v << 8n) | BigInt(b[i]); return v; };
  const p = (1n << 130n) - 5n;
  const r = le(key.subarray(0, 16)) & 0x0ffffffc0ffffffc0ffffffc0fffffffn;
  const s = le(key.subarray(16, 32));
  let h = 0n;
  const block = new Uint8Array(17);
  for (let at = 0; at < msg.length; at += 16) {
    const n = Math.min(16, msg.length - at);
    block.fill(0);
    block.set(msg.subarray(at, at + n));
    block[n] = 1;
    h = ((h + le(block.subarray(0, n + 1))) * r) % p;
  }
  h = (h + s) & ((1n << 128n) - 1n);
  const out = new Uint8Array(16);
  for (let i = 0; i < 16; ++i) { out[i] = Number(h & 0xffn); h >>= 8n; }
  return out;
}

function authData(ad: Uint8Array, cipher: Uint8Array): Uint8Array {
  const pad = (n: number) => (16 - (n % 16)) % 16;
  const total = ad.length + pad(ad.length) + cipher.length + pad(cipher.length) + 16;
  const m = new Uint8Array(total);
  let at = 0;
  m.set(ad, at); at += ad.length + pad(ad.length);
  m.set(cipher, at); at += cipher.length + pad(cipher.length);
  const sizes = (n: number) => { store32(m, at, n >>> 0); store32(m, at + 4, Math.floor(n / 0x100000000)); at += 8; };
  sizes(ad.length); sizes(cipher.length);
  return m;
}

function subkey(key: Uint8Array, nonce: Uint8Array): { k: Uint8Array; n: Uint8Array } {
  if (key.length !== 32 || nonce.length !== 24) throw new Error('XChaCha20-Poly1305 needs a 32-byte key and a 24-byte nonce');
  return { k: hchacha20(key, nonce.subarray(0, 16)), n: nonce.subarray(16, 24) };
}

export function aeadSeal(key: Uint8Array, nonce: Uint8Array, ad: Uint8Array, plain: Uint8Array): Uint8Array {
  const { k, n } = subkey(key, nonce);
  const polyKey = chacha20(k, n, 0, new Uint8Array(64)).subarray(0, 32);
  const cipher = chacha20(k, n, 1, plain);
  const tag = poly1305(polyKey, authData(ad, cipher));
  const out = new Uint8Array(cipher.length + 16);
  out.set(cipher, 0); out.set(tag, cipher.length);
  return out;
}

/** null when the data was altered or the key is wrong. */
export function aeadOpen(key: Uint8Array, nonce: Uint8Array, ad: Uint8Array, sealed: Uint8Array): Uint8Array | null {
  if (sealed.length < 16) return null;
  const { k, n } = subkey(key, nonce);
  const cipher = sealed.subarray(0, sealed.length - 16);
  const polyKey = chacha20(k, n, 0, new Uint8Array(64)).subarray(0, 32);
  const tag = poly1305(polyKey, authData(ad, cipher));
  let diff = 0;
  for (let i = 0; i < 16; ++i) diff |= tag[i] ^ sealed[cipher.length + i];
  if (diff !== 0) return null;
  return chacha20(k, n, 1, cipher);
}

export function randomBytes(n: number): Uint8Array {
  const out = new Uint8Array(n);
  globalThis.crypto.getRandomValues(out);
  return out;
}
