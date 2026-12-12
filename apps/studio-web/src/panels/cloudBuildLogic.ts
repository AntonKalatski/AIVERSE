/** Cloud build card logic (docs/cloud-build.md): pure functions over the cloud_build_* operation results. */

export const CLOUD_PLATFORMS = ['windows', 'linux', 'android', 'macos', 'ios', 'web'] as const;
export type CloudPlatform = typeof CLOUD_PLATFORMS[number];
export const PLATFORM_LABEL: Record<CloudPlatform, string> = {
  windows: 'Windows', linux: 'Linux', android: 'Android', macos: 'macOS', ios: 'iOS', web: 'Web',
};
export const PLATFORM_OUTPUT: Record<CloudPlatform, string> = {
  windows: '.exe (zip)', linux: 'tar.gz', android: '.apk + .aab', macos: '.app (zip)', ios: '.ipa or Simulator app', web: 'web build (zip)',
};

export type CloudSigning = Record<string, {signed: boolean; missing: string[]; withoutSecrets: string; notarized?: boolean}>;
export type CloudCheck = {
  gh: {path: string; version: string} | null;
  login: string | null;
  git?: {git: boolean; repository?: string | null; branch?: string; projectPath?: string; unpushedCommits?: number | null;
    uncommittedFiles?: number; workflowLocal?: boolean; upstream?: string | null};
  repository: {name: string; private: boolean; defaultBranch: string; url: string; actionsMinutesNote: string} | null;
  workflowOnDefaultBranch?: boolean;
  signing?: CloudSigning;
  problems: string[];
  warnings?: string[];
  ready: boolean;
};
export type CloudPlatformState = {state: string; step: string; progress: number; url: string; seconds: number; warnings?: string[]; errors?: string[]};
export type CloudStatus = {
  runId: number; title: string; status: string; conclusion: string | null; url: string; branch?: string; sha?: string; created?: string;
  platforms: Partial<Record<CloudPlatform, CloudPlatformState>>;
  minutes: Record<string, number>; billedMinutesIfPrivate: number;
  artifacts: {name: string; bytes: number; expired: boolean}[];
  downloaded: boolean;
};
export type CloudRun = {runId: number; title: string; status: string; conclusion: string | null; url: string; created?: string; platforms: CloudPlatform[] | null};

export type SetupStep = 'install-gh' | 'login' | 'repository' | 'workflow' | 'push' | 'unpushed' | 'ready';

/** The first thing the user has to do before a cloud build can start. */
export function nextStep(check: CloudCheck | null | undefined): SetupStep {
  if (!check?.gh) return 'install-gh';
  if (!check.login) return 'login';
  if (!check.git?.git || !check.git.repository || !check.repository) return 'repository';
  if (!check.workflowOnDefaultBranch) return check.git.workflowLocal ? 'push' : 'workflow';
  if (check.git.unpushedCommits) return 'unpushed';
  return 'ready';
}

export const STEP_TEXT: Record<SetupStep, string> = {
  'install-gh': 'Install the GitHub CLI: Studio talks to GitHub through it, and it keeps your sign-in.',
  login: 'Sign in to GitHub. The build runs in your repository on your Actions minutes.',
  repository: 'Put the game folder in a GitHub repository (git init, a github.com remote "origin", push).',
  workflow: 'Add the cloud build workflow file to the repository (.github/workflows/aiverse-build.yml).',
  push: 'Commit and push the workflow file to the default branch: GitHub starts only workflows it can see there.',
  unpushed: 'Push your commits: the cloud builds what is on GitHub, not your local changes.',
  ready: 'Ready: pick platforms and build.',
};

/** Signing note for each chosen platform: signed, or what the build is without secrets. */
export function signingNotes(signing: CloudSigning | undefined, platforms: readonly CloudPlatform[]): {platform: CloudPlatform; signed: boolean; text: string}[] {
  const out: {platform: CloudPlatform; signed: boolean; text: string}[] = [];
  for (const p of platforms) {
    if (p === 'linux' || p === 'web') continue;
    const s = signing?.[p];
    if (!s) continue;
    out.push({platform: p, signed: s.signed, text: s.signed ? (p === 'macos' && !s.notarized ? 'signed, not notarized (App Store Connect key missing)' : 'signed')
      : s.withoutSecrets});
  }
  return out;
}

export function minutesNote(check: CloudCheck | null | undefined, platforms: readonly CloudPlatform[]): string {
  if (!check?.repository) return '';
  if (!check.repository.private) return 'Public repository: GitHub-hosted runners are free.';
  const mac = platforms.includes('macos') || platforms.includes('ios');
  const win = platforms.includes('windows');
  return 'Private repository: minutes come from your monthly GitHub quota' +
    (mac ? '; macOS minutes count ×10' : '') + (win ? '; Windows ×2' : '') + '. Your own runner costs nothing.';
}

export function canStart(check: CloudCheck | null | undefined, platforms: readonly CloudPlatform[], config: string, protect: boolean): string | null {
  if (nextStep(check) !== 'ready') return STEP_TEXT[nextStep(check)];
  if (!platforms.length) return 'Choose at least one platform.';
  if (protect && config !== 'Release') return 'Protected builds are Release-only.';
  return null;
}

export function runFinished(status: Pick<CloudStatus, 'status'> | null | undefined): boolean {
  return status?.status === 'completed';
}

export function stateTone(state: string): 'success' | 'warning' | 'danger' | 'neutral' {
  return state === 'success' ? 'success' : state === 'failure' ? 'danger' : state === 'cancelled' ? 'warning' : 'neutral';
}

export function formatSeconds(s: number): string {
  if (!s) return '';
  const m = Math.floor(s / 60);
  return m ? `${m} min ${s % 60 ? (s % 60) + ' s' : ''}`.trim() : `${s} s`;
}

export function parsePlatforms(value: unknown): CloudPlatform[] {
  const list = Array.isArray(value) ? value : typeof value === 'string' ? value.split(/[\s,]+/) : [];
  const set = new Set(list.map(v => String(v).toLowerCase()));
  if (set.has('all')) return [...CLOUD_PLATFORMS];
  return CLOUD_PLATFORMS.filter(p => set.has(p));
}

/** Signing secrets a platform's form sets, in order (cloud_build_secret_set names). */
export const SIGNING_FIELDS: Record<'ios' | 'macos' | 'windows', {name: string; label: string; kind: 'text' | 'secret' | 'file'}[]> = {
  ios: [
    {name: 'APPLE_TEAM_ID', label: 'Apple Team ID', kind: 'text'},
    {name: 'ASC_KEY_ID', label: 'App Store Connect key ID', kind: 'text'},
    {name: 'ASC_ISSUER_ID', label: 'App Store Connect issuer ID', kind: 'text'},
    {name: 'ASC_KEY_P8_BASE64', label: 'App Store Connect key (.p8 file path)', kind: 'file'},
  ],
  macos: [
    {name: 'MACOS_CERT_P12_BASE64', label: 'Developer ID Application certificate (.p12 file path)', kind: 'file'},
    {name: 'MACOS_CERT_PASSWORD', label: 'Certificate password', kind: 'secret'},
  ],
  windows: [
    {name: 'WINDOWS_CERT_PFX_BASE64', label: 'Code signing certificate (.pfx file path)', kind: 'file'},
    {name: 'WINDOWS_CERT_PASSWORD', label: 'Certificate password', kind: 'secret'},
  ],
};
