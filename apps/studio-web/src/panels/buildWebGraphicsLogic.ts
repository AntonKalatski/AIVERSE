/** Web graphics card (docs/webgpu.md): game.json graphics.web edited through studio.buildWebGraphics. */
export type WebGraphicsMode = 'auto' | 'webgpu' | 'webgl2';
export type WebGraphicsInfo = { mode?: WebGraphicsMode; webgpu?: boolean; pack?: boolean; packPath?: string; packBytes?: number; summary?: string } | null | undefined;

export function webGraphicsMode(info: WebGraphicsInfo): WebGraphicsMode {
  return info?.mode === 'webgpu' || info?.mode === 'webgl2' ? info.mode : 'auto';
}

/** Header badge: what players get from the next web build. */
export function webGraphicsSummary(info: WebGraphicsInfo): { label: string; tone: 'success' | 'warning' | 'neutral' } {
  const mode = webGraphicsMode(info);
  if (mode === 'webgl2') return { label: 'WebGL2', tone: 'neutral' };
  if (info?.pack) return { label: 'WebGPU + WebGL2', tone: 'success' };
  return mode === 'webgpu' ? { label: 'No WGSL pack', tone: 'warning' } : { label: 'WebGL2', tone: 'neutral' };
}

export function packSizeText(bytes: number | undefined): string {
  if (!bytes) return '';
  return bytes >= 1024 * 1024 ? `${(bytes / 1024 / 1024).toFixed(1)} MB` : `${Math.max(1, Math.round(bytes / 1024))} KB`;
}

export const MODE_LABELS: Record<WebGraphicsMode, string> = {
  auto: 'Auto: WebGPU when the project has a WGSL pack',
  webgpu: 'WebGPU (WebGL2 fallback)',
  webgl2: 'WebGL2 only',
};
export const WEB_GRAPHICS_INFO = 'WebGPU runs the same game with the WebGL2 renderer tier; the browser falls back to WebGL2 when it has no WebGPU, ' +
  'when the device is lost, or when the WGSL pack misses a shader. The pack (webgpu/shaders.wgslpack) is recorded from a web build of this project ' +
  'with tools/webgpu/record_pack.sh; record it again after shader changes.';
