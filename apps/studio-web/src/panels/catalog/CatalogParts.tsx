import { useEffect, useState, type ReactNode } from 'react';
import { BadgeCheck, ChevronLeft, ChevronRight, Puzzle } from 'lucide-react';
import { StudioProgress } from '../../ui';
import { tr, type StudioLocale } from '../../locale';
import type { StudioPluginMedia, StudioPluginProgress } from '../../types';
import { formatBytes, localText, progressPercent } from '../pluginCatalog';
import './CatalogParts.css';

/**
 * Building blocks of a catalog item page, shared by Plugin Manager and other catalog windows (asset packs):
 * logo, verified mark, media gallery, download progress and info cards. Pure helpers are in ../pluginCatalog.ts.
 */
export function Gallery({ media, locale }: { media: StudioPluginMedia[]; locale: StudioLocale }) {
  const [index, setIndex] = useState(0);
  const [broken, setBroken] = useState<ReadonlySet<string>>(new Set());
  const items = media.filter(m => !broken.has(m.url));
  if (!items.length) return null;
  const at = Math.min(index, items.length - 1);
  const item = items[at];
  const fail = (url: string) => setBroken(prev => new Set(prev).add(url));
  const step = (delta: number) => setIndex((at + delta + items.length) % items.length);
  const caption = localText(item.caption, locale);
  return <figure className="pm-gallery" aria-label={tr(locale, 'Screenshots and videos')}>
    <div className="pm-gallery__stage">
      {item.type === 'video'
        ? <video key={item.url} src={item.url} poster={item.poster || undefined} controls preload="metadata" onError={() => fail(item.url)}/>
        : <img key={item.url} src={item.url} alt={caption} referrerPolicy="no-referrer" onError={() => fail(item.url)}/>}
      {items.length > 1 && <>
        <button type="button" className="pm-gallery__nav is-prev" aria-label={tr(locale, 'Previous')} onClick={() => step(-1)}><ChevronLeft size={18}/></button>
        <button type="button" className="pm-gallery__nav is-next" aria-label={tr(locale, 'Next')} onClick={() => step(1)}><ChevronRight size={18}/></button>
      </>}
    </div>
    {caption && <figcaption>{caption} <span>{at + 1} / {items.length}</span></figcaption>}
    {items.length > 1 && <div className="pm-gallery__thumbs" role="tablist" aria-label={tr(locale, 'Screenshots and videos')}>
      {items.map((m, i) => <button key={m.url} type="button" role="tab" aria-selected={i === at} onClick={() => setIndex(i)}
        aria-label={localText(m.caption, locale) || String(i + 1)}>
        {m.type === 'video' ? (m.poster ? <img src={m.poster} alt="" referrerPolicy="no-referrer" loading="lazy"/> : <span>▶</span>)
          : <img src={m.url} alt="" referrerPolicy="no-referrer" loading="lazy" onError={() => fail(m.url)}/>}
      </button>)}
    </div>}
  </figure>;
}

/** Download or install progress; `name` is what is being installed (a plugin may install its requirements first). */
export function ProgressLine({ progress, name, locale }: { progress?: StudioPluginProgress; name: string; locale: StudioLocale }) {
  const percent = progressPercent(progress);
  const label = !progress ? tr(locale, 'Preparing download…') : progress.phase === 'connect'
    ? tr(locale, 'Connecting to download') + ' ' + name + '…' : progress.phase === 'install'
    ? tr(locale, 'Installing') + ' ' + name + '…'
    : tr(locale, 'Downloading') + ' ' + name + ' · ' + formatBytes(progress.received ?? 0) + ' / ' + formatBytes(progress.total ?? 0)
      + (percent !== undefined ? ' · ' + percent + '%' : '');
  return <div className="pm-progress">
    <StudioProgress value={percent ?? 0} label={label}/>
    <span role="status">{label}</span>
  </div>;
}

export function Logo({ src, size }: { src: string; size: number }) {
  const [failed, setFailed] = useState(false);
  useEffect(() => setFailed(false), [src]);
  return <span className="pm-logo" style={{ width: size, height: size }}>
    {src && !failed ? <img src={src} alt="" referrerPolicy="no-referrer" onError={() => setFailed(true)}/> : <Puzzle size={size * 0.5}/>}
  </span>;
}

/** The check after a title for an item from a verified author (see tools/studio-plugins/verified-authors.json). */
export function Verified({ author, authorName, locale }: { author?: string; authorName?: string; locale: StudioLocale }) {
  const label = tr(locale, 'Verified author') + ': ' + (authorName || author || '');
  return <span className="pm-verified" title={label} aria-label={label} role="img"><BadgeCheck size={15}/></span>;
}

/** A titled card with a definition list (version, dependencies, ...). */
export function CatalogCard({ title, children }: { title: string; children: ReactNode }) {
  return <section className="pm-card" aria-label={title}><h3>{title}</h3>{children}</section>;
}
