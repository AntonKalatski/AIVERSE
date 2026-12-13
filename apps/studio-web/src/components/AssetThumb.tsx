import { useEffect, useRef, useState, type ReactNode } from 'react';
import { invoke, nativeConnected, onNativeEvent } from '../bridge';
import {createThumbnailCache} from './thumbnailCache';

const waiters = new Map<string, Set<() => void>>();
function notify(path: string) { waiters.get(path)?.forEach(fn => fn()); }
const thumbnails=createThumbnailCache(path=>invoke('studio.assetThumbnail',{path}),notify);
let listening = false;
function listen() {
  if (listening) return;
  listening = true;
  onNativeEvent((event, payload) => {
    if (event !== 'asset.thumbnail' || !payload || typeof payload !== 'object') return;
    const path = String((payload as { path?: unknown }).path ?? '');
    thumbnails.finished(path);
  });
}
export function forgetThumbnails() {
  thumbnails.clear();
  waiters.forEach((listeners,path)=>{if(listeners.size){notify(path);thumbnails.load(path)}});
}

export default function AssetThumb({ path, fallback }: { path: string; fallback: ReactNode }) {
  const [, tick] = useState(0);
  const box = useRef<HTMLSpanElement>(null);
  const [visible, setVisible] = useState(false);
  useEffect(() => {
    const el = box.current;
    if (!el || typeof IntersectionObserver === 'undefined') { setVisible(true); return; }
    const io = new IntersectionObserver(entries => { if (entries.some(e => e.isIntersecting)) { setVisible(true); io.disconnect(); } });
    io.observe(el);
    return () => io.disconnect();
  }, []);
  useEffect(() => {
    if (!visible || !nativeConnected()) return;
    listen();
    const set = waiters.get(path) ?? new Set();
    const fn = () => tick(x => x + 1);
    set.add(fn); waiters.set(path, set);
    thumbnails.load(path);
    return () => { set.delete(fn); if(!set.size)waiters.delete(path); };
  }, [visible, path]);
  const url = thumbnails.url(path);
  return <span ref={box} className="studio-assets-thumb">
    {url ? <img src={url} alt="" draggable={false}/> : fallback}
  </span>;
}
