/** Colour swatch helpers: linear 0..1 RGB triplets <-> #rrggbb for <input type="color">. */
const hex2 = (c: number) => Math.round(Math.min(1, Math.max(0, c)) * 255).toString(16).padStart(2, '0');
export function rgbToHex(rgb: number[]): string {
  return '#' + [0, 1, 2].map(i => hex2(Number(rgb?.[i] ?? 0))).join('');
}
export function hexToRgb(hex: string): number[] | null {
  const m = /^#([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})$/i.exec(hex);
  return m ? [1, 2, 3].map(i => Math.round(parseInt(m[i], 16) / 255 * 1000) / 1000) : null;
}
