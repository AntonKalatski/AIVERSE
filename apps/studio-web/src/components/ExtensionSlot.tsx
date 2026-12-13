import { Component, Fragment, useSyncExternalStore, type ReactNode } from 'react';
import { Puzzle } from 'lucide-react';
import { useLocale } from '../locale';
import { contributionRevision, ownerLabel, partChanges, partPlan, slotContributions, subscribeContributions } from '../contributions';

/** Re-renders when any contribution changes (a plugin enabled, disabled or reloaded). */
export function useContributionRevision(): number {
  return useSyncExternalStore(subscribeContributions, contributionRevision, contributionRevision);
}

/** Runs plugin render code as its own component, so an error boundary around it catches what it throws. */
function Call({ run }: { run: () => ReactNode }) { return <>{run()}</>; }

/** One failing contribution hides itself; it never takes the host window down. */
class ContributionBoundary extends Component<{ id: string; children: ReactNode }, { failed: boolean }> {
  state = { failed: false };
  static getDerivedStateFromError() { return { failed: true }; }
  componentDidCatch(error: unknown) { console.warn('Studio contribution failed: ' + this.props.id, error); }
  render() { return this.state.failed ? null : this.props.children; }
}

/** Named place inside a Studio window where registered contributions render, in order. */
export function ExtensionSlot<P>({ slot, props }: { slot: string; props: P }) {
  useContributionRevision();
  const list = slotContributions(slot);
  if (!list.length) return null;
  return <>{list.map(entry => <Fragment key={entry.key}>
    <ContributionBoundary id={entry.key}><Call run={() => (entry.render as (p: P) => ReactNode)(props)}/></ContributionBoundary>
  </Fragment>)}</>;
}

/** Like ContributionBoundary, but a failing override falls back to what it changed instead of disappearing. */
class PartBoundary extends Component<{ id: string; fallback: ReactNode; children: ReactNode }, { failed: boolean }> {
  state = { failed: false };
  static getDerivedStateFromError() { return { failed: true }; }
  componentDidCatch(error: unknown) { console.warn('Studio part override failed: ' + this.props.id, error); }
  render() { return this.state.failed ? this.props.fallback : this.props.children; }
}

/**
 * Built-in content that plugins may wrap, replace or hide (`overridePart`). Without overrides it renders its
 * children unchanged. Ids and props are listed in studioSurfaces.ts.
 */
export function StudioPart<P>({ part, props, children }: { part: string; props: P; children?: ReactNode }) {
  useContributionRevision();
  const plan = partPlan(part);
  if (plan.hidden) return null;
  let content: ReactNode = children ?? null;
  if (plan.replace) {
    const original = content;
    const replace = plan.replace.override.replace as (p: P, o: ReactNode) => ReactNode;
    content = <PartBoundary key={plan.replace.key} id={plan.replace.key} fallback={original}><Call run={() => replace(props, original)}/></PartBoundary>;
  }
  for (const entry of plan.wraps) {
    const inner = content;
    const wrap = entry.override.wrap as (p: P, i: ReactNode) => ReactNode;
    content = <PartBoundary key={entry.key} id={entry.key} fallback={inner}><Call run={() => wrap(props, inner)}/></PartBoundary>;
  }
  return <>{content}</>;
}

/**
 * Marks a dock tab whose window comes from a plugin: a plugin window (plugin:<id>/...) or a built-in window that a
 * plugin replaced or wrapped (window.<panel>). The tooltip names the plugin and its version.
 */
export function PluginTabMark({ panel }: { panel: string }) {
  useContributionRevision();
  const locale = useLocale();
  const ru = locale === 'ru';
  let text = '';
  if (panel.startsWith('plugin:')) {
    const owner = panel.slice('plugin:'.length).split('/')[0];
    text = (ru ? 'Окно плагина ' : 'Window of plugin ') + ownerLabel(owner);
  } else {
    const changes = partChanges('window.' + panel).filter(c => c.change !== 'hide');
    if (!changes.length) return null;
    const names = [...new Set(changes.map(c => ownerLabel(c.owner)))].join(', ');
    text = changes.some(c => c.change === 'replace') ? (ru ? 'Окно заменено плагином ' : 'Window replaced by plugin ') + names
      : (ru ? 'Окно дополнено плагином ' : 'Window extended by plugin ') + names;
  }
  return <span className="plugin-tab-mark" title={text} aria-label={text} role="img"><Puzzle size={11} aria-hidden="true"/></span>;
}
