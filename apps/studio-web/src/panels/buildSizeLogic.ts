/** Shipped build size card (docs/build-size.md): game.json "packaging" fields edited through studio.buildSize. */
export type BuildSizeSettings = { optimizeSize: boolean; engineModules: 'all' | 'auto' | 'custom'; androidEmulatorAbi: boolean };
export type BuildSizeChanges = Partial<{ optimizeSize: boolean; autoModules: boolean; androidEmulatorAbi: boolean }>;
export type BuildSizeInfo = { optimizeSize?: boolean; engineModules?: string; androidAbis?: unknown } | null | undefined;

/** Defaults match aiversebuild: size optimisation on, engine modules selected automatically (since 4.1.0), Release APK arm64-v8a only. */
export function buildSizeSettings(info: BuildSizeInfo): BuildSizeSettings {
  const modules = info?.engineModules === 'all' || info?.engineModules === 'custom' ? info.engineModules : 'auto';
  const abis = Array.isArray(info?.androidAbis) ? info.androidAbis : [];
  return { optimizeSize: info?.optimizeSize !== false, engineModules: modules, androidEmulatorAbi: abis.includes('x86_64') };
}

export function buildSizeDiff(saved: BuildSizeSettings, draft: BuildSizeSettings): BuildSizeChanges {
  const out: BuildSizeChanges = {};
  if (saved.optimizeSize !== draft.optimizeSize) out.optimizeSize = draft.optimizeSize;
  if (saved.engineModules !== draft.engineModules && draft.engineModules !== 'custom') out.autoModules = draft.engineModules === 'auto';
  if (saved.androidEmulatorAbi !== draft.androidEmulatorAbi) out.androidEmulatorAbi = draft.androidEmulatorAbi;
  return out;
}

/** One-line state for the card header. */
export function buildSizeSummary(s: BuildSizeSettings): string {
  if (!s.optimizeSize) return 'Off';
  return s.engineModules === 'all' ? 'On · all modules' : 'On';
}

export const OPTIMIZE_INFO = 'Release builds drop code nothing calls, strip the symbol table and leave out shader text the platform never compiles. ' +
  'Debug builds are never changed. Measured on a small demo: Linux 63.6 → 49.7 MB.';
export const MODULES_INFO = 'Link only the optional engine modules the project data needs (FX, Spine, gamepad, model loaders, simulation systems). ' +
  'The default since 4.1.0; off links every optional module (packaging.engineModules: ["all"]). Add a module by name if only a script uses it. Measured on a small web demo: 18 % smaller download.';
export const ABI_INFO = 'The Release APK carries arm64-v8a only (every 64-bit phone). Add x86_64 only to run Release builds in the Android emulator: it doubles the native code.';
