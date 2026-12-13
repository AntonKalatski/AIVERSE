import { useEffect, useState } from 'react';
import { invoke, nativeConnected, onNativeEvent } from '../bridge';
import { selectionIndex, type SelectionMark } from './collabLogic';

/** Objects other participants of a collaborative session have selected (docs/collab.md, C5).
 *  Empty outside a session; refreshed on the host's collab.changed event. */
export function useCollabSelection(): Map<string, SelectionMark[]> {
  const [index, setIndex] = useState<Map<string, SelectionMark[]>>(() => new Map());
  useEffect(() => {
    if (!nativeConnected()) return;
    let alive = true;
    const load = () => invoke('studio.collabStatus', {}).then(s => { if (alive) setIndex(selectionIndex(s)); }).catch(() => {});
    void load();
    const off = onNativeEvent(event => { if (event === 'collab.changed') void load(); });
    return () => { alive = false; off(); };
  }, []);
  return index;
}
