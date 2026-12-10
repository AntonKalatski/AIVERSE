// Pure archive-list filtering. No access to native files, world or transactions.
export type MarkupArchiveFilter = 'all'|'game'|'scene'|'comparison'|'invalid';
export interface MarkupArchiveRow {
  id:string; surface:'game'|'scene'|'invalid'; summary:string; comparison?:boolean;
}
export function filterMarkupHistory<T extends MarkupArchiveRow>(
  rows:readonly T[], query:string, filter:MarkupArchiveFilter
):T[] {
  const tokens=query.trim().toLowerCase().split(/\s+/).filter(Boolean);
  return rows.filter(row=>{
    if(filter==='comparison'){
      if(row.surface!=='game'||row.comparison!==true)return false;
    }else if(filter!=='all'&&row.surface!==filter)return false;
    const searchable=[row.id,row.surface,row.summary,row.comparison?'comparison before after final':''].join(' ').toLowerCase();
    return tokens.every(token=>searchable.includes(token));
  });
}

// Only an independent, same-surface reviewed archive can be a new visual
// comparison. The native owner still validates the exact journal and receipt.
export function eligibleMarkupRecheck(rows:readonly MarkupArchiveRow[], sourceId:string,
  surface:'game'|'scene', existing:readonly {captureId:string}[], captureId:string):boolean {
  return captureId!==sourceId&&!existing.some(check=>check.captureId===captureId)&&
    rows.some(row=>row.id===captureId&&row.surface===surface&&!row.comparison);
}
