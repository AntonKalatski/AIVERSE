// Per-mark notes mirror engine/markup/MarkupSession.h (MaxNoteBytes, validNote,
// hasInstruction). The native owner re-validates; this only drives the UI state.
export const MARKUP_NOTE_MAX_BYTES=512;
export function markupNoteBytes(v:string):number {return new TextEncoder().encode(v).length;}
export function markupNoteValid(v:string):boolean {
  if(markupNoteBytes(v)>MARKUP_NOTE_MAX_BYTES)return false;
  for(let i=0;i<v.length;i++){const c=v.charCodeAt(i);if(c<0x20||c===0x7f)return false;}
  return true;
}
export function markupHasText(v:string):boolean {return /[^ \t\r\n]/.test(v);}
// A submission needs words: the overall comment or at least one mark note.
export function markupHasInstruction(strokes:readonly {note?:string}[],comment:string):boolean {
  return markupHasText(comment)||strokes.some(s=>markupHasText(s.note??''));
}
// Badge anchor in normalized frame space: top-left of the mark's bounds, kept inside the frame.
export function markupBadgePoint(points:readonly (readonly [number,number])[]):[number,number] {
  if(!points.length)return [0,0];
  let x=1,y=1;for(const p of points){x=Math.min(x,p[0]);y=Math.min(y,p[1]);}
  return [Math.max(0,Math.min(1,x)),Math.max(0,Math.min(1,y))];
}
// Wire payload: blank notes are omitted so drafts stay byte-identical to the comment-only form.
export function markupWireStrokes<T extends {tool:string;points:unknown;note?:string}>(strokes:readonly T[]):T[] {
  return strokes.map(s=>(markupHasText(s.note??'')?{tool:s.tool,points:s.points,note:s.note}:{tool:s.tool,points:s.points}) as T);
}
