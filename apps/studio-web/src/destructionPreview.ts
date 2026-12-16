// SHATTER destruction panel logic (no React): request building for destruction_preview and a summary of its reply.
// Kept pure so tests/destructionPreview.test.mjs can check it without a browser.
export type Json=Record<string,unknown>;
export type ShotForm={kind:'chunk'|'area';chunk:string;amount:number;at:[number,number,number];radius:number};
export type RuntimeForm={enabled:boolean;pieces:number;grid:number;maxLevel:number;minSize:number;bondPerFace:number};

const clampInt=(v:number,lo:number,hi:number)=>Math.min(hi,Math.max(lo,Math.round(Number.isFinite(v)?v:lo)));

export function shotRequest(s:ShotForm):Json{
  const amount=clampInt(s.amount,1,1<<30);
  if(s.kind==='chunk')return {chunk:s.chunk,amount};
  return {at:s.at.map(v=>Number.isFinite(v)?v:0),radius:Math.min(128,Math.max(1/256,Number.isFinite(s.radius)?s.radius:1)),amount};
}
export function previewRequest(name:string,shots:ShotForm[],ticks:number,runtime:RuntimeForm,debris:'gameplay'|'cosmetic'):Json{
  const r:Json={name,shots:shots.map(shotRequest),ticks:clampInt(ticks,1,2000),debris};
  if(runtime.enabled)r.runtimeFracture={pieces:clampInt(runtime.pieces,2,32),grid:clampInt(runtime.grid,2,32),
    maxLevel:clampInt(runtime.maxLevel,1,7),minSize:Math.max(0,Number(runtime.minSize)||0),bondPerFace:clampInt(runtime.bondPerFace,1,1e9)};
  return r;
}
export type PreviewSummary={standing:number;broken:number;fallen:number;dormant:number;splitPieces:number;debrisBodies:number;
  restingBodies:number;checksum:string;chunks:{id:string;state:string;health:number}[]};
export function summarizePreview(reply:Json):PreviewSummary{
  const chunks=Array.isArray(reply.chunks)?reply.chunks.filter((c):c is Json=>!!c&&typeof c==='object'):[];
  const count=(s:string)=>chunks.filter(c=>c.state===s).length;
  return {standing:count('standing'),broken:count('broken'),fallen:count('fallen'),dormant:count('dormant'),
    splitPieces:Number(reply.splitPieces??0),debrisBodies:Number(reply.debrisBodies??0),restingBodies:Number(reply.restingBodies??0),
    checksum:String(reply.checksum??''),chunks:chunks.map(c=>({id:String(c.id??''),state:String(c.state??''),health:Number(c.health??0)}))};
}
