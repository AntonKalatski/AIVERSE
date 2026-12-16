import { useEffect, useMemo, useState } from 'react';
import { invoke } from '../bridge';
import type { StudioInputAsset, StudioResult } from '../types';
import { StudioAlert } from '../ui';

type Context = StudioInputAsset['contexts'][number];
type Report = StudioResult['studio.inputConflicts'];

export default function ContextBindingWarnings({ actions, context }: {
  actions: StudioInputAsset['actions'];
  context: Context;
}) {
  // The global report compares active contexts. Ask the same native resolver
  // about this context in isolation, including dormant contexts like XR.UI.
  const scope = useMemo<StudioInputAsset>(() => ({
    version: 1, actions, contexts: [{ ...context, active: true }],
  }), [actions, context]);
  const [checked, setChecked] = useState<{ scope: StudioInputAsset; report?: Report }>();

  useEffect(() => {
    if (context.mappings.length < 2) return;
    let current = true;
    const timer = window.setTimeout(() => {
      void invoke('studio.inputConflicts', { asset: scope }).then(
        report => { if (current) setChecked({ scope, report }); },
        () => { if (current) setChecked({ scope }); },
      );
    }, 250);
    return () => { current = false; window.clearTimeout(timer); };
  }, [scope, context.mappings.length]);

  if (checked?.scope !== scope) return null;
  const { report } = checked;
  if (!report) return <StudioAlert tone="warning">Unable to check these bindings. Use Check conflicts for details.</StudioAlert>;
  if (!report.total) return null;
  return <StudioAlert tone="warning" className="ptp__binding-warning" data-binding-warning={context.name}
    title={context.active === false ? 'Shared controls in this inactive context' : 'Shared controls in this context'}>
    {report.rows.slice(0, 3).map((row, i) => <div key={i}>
      {row.higher} {row.shadowed ? 'blocks' : 'shares a control with'} {row.lower}
    </div>)}
    {report.total > 3 && <div>{report.total - 3} more binding pairs</div>}
  </StudioAlert>;
}
