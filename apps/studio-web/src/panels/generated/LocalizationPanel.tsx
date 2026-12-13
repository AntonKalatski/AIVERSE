import { useEffect, useRef, useState } from 'react';
import type { StudioSnapshot } from '../../types';
import { invoke, nativeConnected } from '../../bridge';
import { copyText } from '../../clipboard';
import { StudioPanel, StudioSection, StudioButton, StudioBadge, StudioAlert, StudioEmptyState, StudioProgress, StudioInput, StudioTabs } from '../../ui';
import './LocalizationPanel.css';

// Localization: languages of the game, what is left to translate, the agent translation round trip
// (i18n_pending -> the agent translates -> i18n_apply), fonts for CJK / Arabic / Hebrew and whether text fits
// the screens. Every action is a Workspace op, the same ones the MCP agent calls (docs/localization.md).
type Scope = 'game' | 'engine';
type Lang = { language: string; name: string; direction: 'ltr' | 'rtl'; source?: boolean; total: number; translated?: number; todo?: number;
  missing?: number; hasTable?: boolean; missingGlyphs?: number; suggestedFont?: string };
type Status = { scope: Scope; sourceLanguage: string; languages: Lang[]; siteLanguages: string[]; summary: string };
type Pending = { key: string; source: string | Record<string, string>; placeholders?: string[]; forms?: string[] };
type Batch = { language: string; strings: Pending[]; remaining: number; pluralForms: string[] };
type Issue = { severity: string; key: string; message: string };
type Overflow = { document: string; element: string; text: string; overflowX: number; overflowY: number; clipped: boolean };
type FitRun = { language: string; screen: string; overflows?: Overflow[]; error?: string };
type Wide = { language: string; key: string; source: string; text: string; ratio: number };
type FontRow = { language: string; missingCount: number; missing?: string; keys?: string[]; suggestedFont?: string; fonts: string[] };
type Tab = 'translate' | 'fit' | 'fonts';

const sourceText = (s: Pending['source']) => typeof s === 'string' ? s : Object.entries(s).map(([f, t]) => f + ': ' + t).join(' · ');

function agentTask(lang: string, scope: Scope): string {
  const scopeArg = scope === 'engine' ? ', "scope": "engine"' : '';
  return `Translate the AIVERSE ${scope === 'engine' ? 'engine' : 'game'} strings into ${lang}.\n` +
    `1. MCP i18n_pending {"lang": "${lang}", "limit": 80${scopeArg}} returns the strings and the rules.\n` +
    `2. Translate them yourself (short UI text, keep {placeholders}, all plural forms listed).\n` +
    `3. MCP i18n_apply {"lang": "${lang}", "translations": {key: text}${scopeArg}}; fix refused answers and resend.\n` +
    `4. Repeat while "remaining" > 0, then run i18n_fonts and i18n_fit_check {"langs": ["${lang}"]}.`;
}

function Localization({projectPath}:{projectPath:string}) {
  const [scope, setScope] = useState<Scope>('game');
  const [status, setStatus] = useState<Status | null>(null), [error, setError] = useState(''), [note, setNote] = useState('');
  const [busy, setBusy] = useState(''), [tab, setTab] = useState<Tab>('translate');
  const [lang, setLang] = useState(''), [batch, setBatch] = useState<Batch | null>(null), [drafts, setDrafts] = useState<Record<string, string>>({});
  const [issues, setIssues] = useState<Issue[]>([]), [newLang, setNewLang] = useState('');
  const [fit, setFit] = useState<FitRun[] | null>(null), [wide, setWide] = useState<Wide[] | null>(null), [fonts, setFonts] = useState<FontRow[] | null>(null);
  const generation = useRef(0);
  const connected = nativeConnected();

  async function op<T>(name: string, params: Record<string, unknown>, label: string): Promise<T | null> {
    const token = generation.current;
    setBusy(label); setError('');
    try {
      const reply = await invoke('studio.op', {op: name, params, expectedProject: projectPath});
      return token === generation.current ? reply.result as T : null;
    } catch (e) { if (token === generation.current) setError(e instanceof Error ? e.message : String(e)); return null; }
    finally { if (token === generation.current) setBusy(''); }
  }
  async function refresh(nextScope = scope) {
    const s = await op<Status>('i18n_status', {scope: nextScope}, 'Reading tables…');
    if (s) setStatus(s);
  }
  async function openPending(l: string) {
    setLang(l); setIssues([]); setDrafts({});
    const b = await op<Batch>('i18n_pending', {lang: l, limit: 60, scope}, 'Loading strings…');
    if (b) setBatch(b);
  }
  async function apply() {
    if (!lang) return;
    const translations: Record<string, unknown> = {};
    for (const [key, value] of Object.entries(drafts)) {
      if (!value.trim()) continue;
      // plural keys: "one: … | other: …" typed on one line
      if (value.includes('|') && /^\s*(zero|one|two|few|many|other)\s*:/.test(value)) {
        const forms: Record<string, string> = {};
        for (const part of value.split('|')) { const m = part.match(/^\s*(\w+)\s*:\s*(.*)$/); if (m) forms[m[1]] = m[2].trim(); }
        translations[key] = forms;
      } else translations[key] = value;
    }
    if (!Object.keys(translations).length) return;
    const r = await op<{applied: string[]; issues: Issue[]; summary: string}>('i18n_apply', {lang, translations, scope}, 'Writing translations…');
    if (!r) return;
    setIssues(r.issues); setNote(r.summary);
    await openPending(lang); await refresh();
  }
  async function addLanguages(languages: string[]) {
    const r = await op<{summary: string}>('i18n_languages_add', {languages}, 'Adding languages…');
    if (r) { setNote(r.summary); setNewLang(''); await refresh(); }
  }

  useEffect(() => { ++generation.current; setBatch(null); setLang(''); setFit(null); setWide(null); setFonts(null); if (projectPath && connected) void refresh(scope); }, [projectPath, connected, scope]);

  if (!projectPath) return <StudioPanel title="Localization"><StudioEmptyState title="Open a project"/></StudioPanel>;
  if (!connected) return <StudioPanel title="Localization"><StudioEmptyState title="Native Studio required"/></StudioPanel>;
  const targets = (status?.languages ?? []).filter(l => !l.source);
  const missingSite = (status?.siteLanguages ?? []).filter(s => !(status?.languages ?? []).some(l => l.language === s));
  return <StudioPanel title="Localization" eyebrow="PROJECT / LANGUAGES" subtitle={status?.summary ?? 'String tables, agent translation, fonts, text fit'}
    actions={<StudioBadge tone={busy ? 'accent' : 'neutral'}>{busy || (scope === 'engine' ? 'Engine tables' : 'Game tables')}</StudioBadge>}>
    <div className="au-stack localization">
      {error && <StudioAlert tone="danger">{error}</StudioAlert>}
      {note && !error && <StudioAlert tone="success">{note}</StudioAlert>}
      <div className="localization-bar">
        <StudioTabs label="Tables" selected={scope} onChange={(s: Scope) => setScope(s)}
          items={[{id: 'game', label: 'Game'}, {id: 'engine', label: 'Engine'}]}/>
        {scope === 'game' && <>
          <StudioInput aria-label="Language tag" placeholder="de, pt-BR, ar…" value={newLang} onChange={e => setNewLang(e.target.value)}/>
          <StudioButton disabled={!newLang.trim() || !!busy} onClick={() => void addLanguages(newLang.split(',').map(s => s.trim()).filter(Boolean))}>Add language</StudioButton>
          {missingSite.length > 0 && <StudioButton disabled={!!busy} onClick={() => void addLanguages(['site'])}>Add the 9 site languages ({missingSite.length} new)</StudioButton>}
        </>}
      </div>
      <StudioSection title={'Languages · source ' + (status?.sourceLanguage ?? '…')}>
        <div className="localization-langs">
          {(status?.languages ?? []).map(l => {
            const done = l.source ? l.total : (l.translated ?? 0);
            return <button key={l.language} type="button" className={'localization-lang' + (l.language === lang ? ' is-selected' : '')}
              disabled={l.source || !!busy} onClick={() => void openPending(l.language)}>
              <span className="localization-lang-head"><strong>{l.language}</strong><span>{l.name}</span>
                {l.direction === 'rtl' && <StudioBadge tone="accent">RTL</StudioBadge>}
                {l.source && <StudioBadge>source</StudioBadge>}
                {!!l.missingGlyphs && <StudioBadge tone="warning">{l.missingGlyphs} glyphs missing</StudioBadge>}</span>
              <StudioProgress label={done + ' / ' + l.total + (l.source ? '' : ' · TODO ' + (l.todo ?? 0) + ' · missing ' + (l.missing ?? 0))} value={done} max={Math.max(1, l.total)}/>
            </button>;
          })}
        </div>
      </StudioSection>
      <StudioTabs label="Localization views" selected={tab} onChange={setTab}
        items={[{id: 'translate', label: 'Translate'}, {id: 'fonts', label: 'Fonts'}, {id: 'fit', label: 'Text fit'}]}/>
      {tab === 'translate' && (!lang ? <StudioEmptyState title="Pick a language" description="Strings left to translate appear here. An agent can translate all of them at once."/> :
        <StudioSection title={lang + ': ' + ((batch?.strings.length ?? 0) + (batch?.remaining ?? 0)) + ' to translate'}>
          <div className="localization-actions">
            <StudioButton variant="primary" onClick={() => void copyText(agentTask(lang, scope)).then(ok => setNote(ok ? 'Task for the agent copied: paste it into the agent chat.' : 'Copy failed'))}>Copy task for the agent</StudioButton>
            <StudioButton disabled={!Object.values(drafts).some(v => v.trim()) || !!busy} onClick={() => void apply()}>Apply my translations</StudioButton>
          </div>
          {issues.length > 0 && <StudioAlert tone="warning">{issues.map(i => i.key + ': ' + i.message).join('\n')}</StudioAlert>}
          {!batch?.strings.length ? <StudioEmptyState title="Everything is translated"/> :
            <div className="localization-rows">{batch.strings.map(s => <label key={s.key} className="localization-row">
              <span className="localization-key">{s.key}{s.placeholders?.length ? <small> · keep {s.placeholders.map(p => '{' + p + '}').join(' ')}</small> : null}</span>
              <span className="localization-source">{sourceText(s.source)}</span>
              <StudioInput aria-label={'Translation of ' + s.key} value={drafts[s.key] ?? ''}
                placeholder={s.forms ? s.forms.map(f => f + ': …').join(' | ') : 'translation'}
                dir={status?.languages.find(l => l.language === lang)?.direction === 'rtl' ? 'rtl' : undefined}
                onChange={e => setDrafts(d => ({...d, [s.key]: e.target.value}))}/>
            </label>)}</div>}
          {!!batch?.remaining && <small>{batch.remaining} more after these; apply to load the next ones.</small>}
        </StudioSection>)}
      {tab === 'fonts' && <StudioSection title="Characters without a glyph in the UI fonts">
        <StudioButton disabled={!!busy} onClick={() => void op<{languages: FontRow[]}>('i18n_fonts', {scope}, 'Checking fonts…').then(r => r && setFonts(r.languages))}>Check fonts</StudioButton>
        {fonts && <div className="localization-rows">{fonts.map(f => <div key={f.language} className="localization-row">
          <span className="localization-key">{f.language}</span>
          {f.missingCount ? <span>{f.missingCount} missing: <span className="localization-glyphs">{f.missing}</span> · add {f.suggestedFont || 'a Noto Sans font'} and "@font" to lang/{f.language}.json</span>
            : <StudioBadge tone="success">covered</StudioBadge>}
          <small>{f.fonts.join(' → ')}</small>
        </div>)}</div>}
      </StudioSection>}
      {tab === 'fit' && <StudioSection title="Does the text fit?">
        <div className="localization-actions">
          <StudioButton disabled={!!busy} onClick={() => void op<{wide: Wide[]}>('i18n_fit_estimate', {scope}, 'Measuring…').then(r => r && setWide(r.wide))}>Estimate widths</StudioButton>
          {scope === 'game' && <StudioButton variant="primary" disabled={!!busy} onClick={() => void op<{runs: FitRun[]}>('i18n_fit_check', {}, 'Running the game on a small phone…').then(r => r && setFit(r.runs))}>Check on screens (small phone, every language + pseudo)</StudioButton>}
        </div>
        {wide && (!wide.length ? <StudioBadge tone="success">No translation is much wider than its source</StudioBadge> :
          <div className="localization-rows">{wide.map(w => <div key={w.language + w.key} className="localization-row">
            <span className="localization-key">{w.language} · {w.key} · ×{w.ratio.toFixed(2)}</span><span className="localization-source">{w.source}</span><span>{w.text}</span>
          </div>)}</div>)}
        {fit && <div className="localization-rows">{fit.map(r => <div key={r.language + r.screen} className="localization-row">
          <span className="localization-key">{r.language} · {r.screen}</span>
          {r.error ? <StudioAlert tone="danger">{r.error}</StudioAlert> : !r.overflows?.length ? <StudioBadge tone="success">fits</StudioBadge> :
            <ul className="localization-overflows">{r.overflows.map((o, i) => <li key={i}><strong>{o.text}</strong> · {o.element}
              {o.overflowX > 0 && ' · ' + Math.round(o.overflowX) + ' px too wide'}{o.overflowY > 0 && ' · ' + Math.round(o.overflowY) + ' px too tall'}{o.clipped && ' · cut off'}</li>)}</ul>}
        </div>)}</div>}
      </StudioSection>}
      {targets.length === 0 && scope === 'game' && status && <small>Only the source language so far: add languages above.</small>}
    </div>
  </StudioPanel>;
}

export default function LocalizationPanel({snapshot}:{snapshot:StudioSnapshot|null}) {
  const projectPath = snapshot?.project.path ?? '';
  return <Localization key={projectPath} projectPath={projectPath}/>;
}
