import { dialTarget } from './link.ts';

/** Problem with an address typed for the browser participant, or '' (docs/collab.md, C10). */
export function webAddressError(address: string, pageProtocol = typeof location !== 'undefined' ? location.protocol : 'http:'): string {
  const a = address.trim();
  if (!a) return '';
  if (!dialTarget(a)) return 'Use ws://host:port, wss://…, relay+ws://host:port/<room> or relay+wss://host/<room>';
  if (pageProtocol === 'https:' && /^(relay\+)?ws:/.test(a) && !/\/\/(127\.0\.0\.1|localhost)[:/]/.test(a))
    return 'This page is served over HTTPS: the browser only allows wss:// (a relay behind TLS)';
  return '';
}
