/** Pure helpers of the Build panel's Protection card (tested without React). docs/protected-build.md */
import type { StudioProtection } from '../types';

export type ProtectionMode = 'off' | 'basic' | 'strengthened';

/** game.json "protection" with the build tool's defaults filled in. */
export function protectionSettings(raw: Partial<StudioProtection> | null | undefined): StudioProtection {
  const p = raw && typeof raw === 'object' ? raw : {};
  return {
    encryptAssets: p.encryptAssets === true,
    stripSymbols: p.stripSymbols !== false,
    keySource: p.keySource === 'server' ? 'server' : 'derived',
    keyServer: typeof p.keyServer === 'string' ? p.keyServer : '',
    offlineAfterActivation: p.offlineAfterActivation !== false,
    antiDebug: p.antiDebug === true,
    obfuscateCode: p.obfuscateCode !== false,
  };
}

export function protectionMode(p: StudioProtection): ProtectionMode {
  if (!p.encryptAssets) return 'off';
  return p.keySource === 'server' ? 'strengthened' : 'basic';
}

/** Fields a mode sets; the rest (strip, anti-debug, key server, offline start) stay as the user left them. */
export function modeChanges(mode: ProtectionMode): Partial<StudioProtection> {
  if (mode === 'off') return { encryptAssets: false };
  return { encryptAssets: true, keySource: mode === 'strengthened' ? 'server' : 'derived' };
}

/** Same rule as the build tool (engine/pack/ProtectedKey.cpp validKeyServerUrl). */
export function validKeyServer(url: string): boolean {
  if (url.length > 2048 || /[\s"'\\<>\u007f-\uffff]/.test(url) || /[\u0000-\u001f]/.test(url)) return false;
  if (url.startsWith('https://')) return url.length > 8 && url[8] !== '/';
  return /^http:\/\/(localhost|127\.0\.0\.1)(?=$|[:/])/.test(url);
}

export type ModeInfo = { label: string; summary: string; does: string; outcome: string; cost: string };

export const MODES: Record<ProtectionMode, ModeInfo> = {
  off: {
    label: 'Off',
    summary: 'Ordinary build',
    does: 'Content is packed as usual and code symbols stay readable.',
    outcome: 'Any .rpak tool, or an AI agent, can unpack the assets and copy the game.',
    cost: 'None. Use it for development and internal tests.',
  },
  basic: {
    label: 'Basic · offline key',
    summary: 'Encrypted content, key hidden in the game',
    does: 'Every file in the content pack and the pack\'s file list are encrypted (XChaCha20-Poly1305); files are decrypted in memory when they load. ' +
      'A new key is generated for each build and hidden in the game binary in a layout unique to that build. ' +
      'Plaintext copies are wiped right after upload, and the game opens only its own content pack.',
    outcome: 'Generic unpackers and AI-assisted extraction get nothing usable; tampered files are rejected. ' +
      'A determined reverse engineer can still dig the key out of the binary.',
    cost: '16 bytes per file and a negligible load-time cost. Works fully offline.',
  },
  strengthened: {
    label: 'Strengthened · online key',
    summary: 'Encrypted content, key only on your server',
    does: 'Content is encrypted and the key is not in the game at all. On its first launch on a device the game ' +
      'activates with your key server and then, if allowed, starts offline from a per-device activation.',
    outcome: 'A copied build does not start without your server, and you can revoke a leaked build on the server. ' +
      'Neither the game nor the server data alone opens the content.',
    cost: 'The first launch on each device needs the internet and a key server you run. Each build writes its ' +
      'activation record to Builds/protected-keys/ for upload (reference server: tools/protected_build/key_server.py). ' +
      'Web: the page activates before the game starts, so your server must allow the game\'s site (CORS).',
  },
};

export const STRIP_INFO = 'Hides internal function names and strips the symbol table of Release binaries ' +
  '(Web: the WebAssembly name section). The code is harder to read; behaviour does not change. ' +
  'Control-flow flattening is not available.';

export const OBFUSCATE_INFO = 'Hides the engine\'s protection strings and constants, and the ones you mark with ' +
  'AIVERSE_OBF(...) in your native modules, with a new seed for every build. On Android and Linux the linker also ' +
  'shuffles the code layout per build, so a pattern found in one build does not match the next.';

export const ANTIDEBUG_INFO = 'The game refuses to open its content while a debugger is attached ' +
  '(Windows, macOS, iOS, Linux and Android). A speed bump against stepping through the key code, not a wall: ' +
  'leave it off while you profile or debug a Release build yourself.';

/** Warnings for the selected platform and configuration. */
export function protectionNotes(p: StudioProtection, target: string, config: string, markupRelease = false): string[] {
  const notes: string[] = [];
  const mode = protectionMode(p);
  if (mode === 'off') return notes;
  if (markupRelease) notes.push('MARKUP in Release is on: a protected build cannot carry MARKUP, LivePatch and the Agent Bridge. Turn MARKUP in Release off to apply protection.');
  if (config === 'Debug') notes.push('Debug builds are never protected (MARKUP, LivePatch and Agent Bridge stay available). Choose Release to build protected.');
  if (mode === 'strengthened' && target === 'web') notes.push('Web: your key server must allow the game\'s site (CORS), for example key_server.py --allow-origin https://your.site.');
  if (mode === 'strengthened' && !validKeyServer(p.keyServer)) notes.push('Enter the key server address: https://… (plain http only for localhost testing).');
  return notes;
}

/** Only the fields that differ from the saved settings. */
export function protectionDiff(saved: StudioProtection, draft: StudioProtection): Partial<StudioProtection> {
  const out: Partial<StudioProtection> = {};
  for (const key of Object.keys(draft) as (keyof StudioProtection)[])
    if (draft[key] !== saved[key]) (out as Record<string, unknown>)[key] = draft[key];
  return out;
}
