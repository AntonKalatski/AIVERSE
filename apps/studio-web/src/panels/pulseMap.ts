import type {PulseSummary, PulseProjectMap, PulseFrame, StudioSnapshot} from '../types';

export type PulsePlan = {status:'ready'; map:PulseProjectMap} |
  {status:'unverified'|'mismatch'|'dirty'|'unsupported'|'stale'};

const fingerprint=(s:string)=>typeof s==='string' && /^[a-f0-9]{16}$/.test(s);
const positive=(n:number)=>Number.isSafeInteger(n) && n>0;
const point=(p:number[])=>Array.isArray(p) && p.length===2 && p.every(Number.isFinite);

// The current scope can change while a local report is on screen. Drop the
// overlay only, retaining the original capture for non-spatial inspection.
export function verifiedPlan(data:PulseSummary, snapshot:StudioSnapshot|null):PulsePlan {
  const p=data.projectMap, scope=snapshot?.graphDocument;
  if (!p || p.status!=='ready') return {status:p?.status??'unverified'};
  if (snapshot?.project.dirty) return {status:'dirty'};
  if (!scope?.mapPath || !scope.projectPath || scope.projectPath!==snapshot?.project.path ||
      p.epoch!==scope.epoch || p.revision!==scope.revision) return {status:'stale'};
  if (!fingerprint(p.projectIdentity) || !fingerprint(p.mapIdentity) ||
      p.projectIdentity!==data.projectIdentity || p.mapIdentity!==data.mapIdentity ||
      p.captureSha256!==data.captureSha256 || !/^map\.(0|[1-9]\d*)$/.test(p.mapRegion) ||
      p.mapRegion!==data.mapRegion || data.hotspots.some(g=>g.region!==p.mapRegion))
    return {status:'mismatch'};
  if (![p.width,p.height,p.stride,data.cellSize].every(positive) ||
      p.stride!==Math.ceil(Math.max(p.width,p.height)/96) ||
      !Array.isArray(p.terrain) || p.terrain.length!==Math.ceil(p.width/p.stride)*Math.ceil(p.height/p.stride) ||
      !p.terrain.every(v=>Number.isInteger(v) && v>=0 && v<=0xffffff) ||
      !Array.isArray(p.objects) || p.objects.length>512 || !p.objects.every(point) ||
      !Array.isArray(p.roads) || p.roads.length>512 ||
      !p.roads.every(edge=>point(edge) && edge.every(i=>Number.isInteger(i) && i>=0 && i<p.objects.length)))
    return {status:'unverified'};
  return {status:'ready',map:p};
}

// Never snap a negative or off-map camera to the nearest visible border.
// Coordinates are world units, independent of the sampled terrain stride.
export function mapPeaks(data:PulseSummary, map:PulseProjectMap, layer:number|null) {
  const size=data.cellSize;
  const byCell=new Map<string,{index:number;x:number;z:number;width:number;height:number;eyeX:number;eyeZ:number}>();
  let omitted=0;
  data.hotspots.forEach(({cell,worstEye:eye,peakMs,region},index)=>{
    if (layer!==null && cell?.[1]!==layer) return;
    if (region!==map.mapRegion || !cell || !Array.isArray(eye) || eye.length!==3 ||
        !eye.every((v,i)=>Number.isFinite(v) && Math.floor(v/size)===cell[i]) ||
        eye[0]<0 || eye[0]>=map.width || eye[2]<0 || eye[2]>=map.height) {
      ++omitted;
      return;
    }
    const x=cell[0]*size, z=cell[2]*size, key=x+','+z;
    const prev=byCell.get(key);
    if (!prev || data.hotspots[prev.index].peakMs<peakMs)
      byCell.set(key,{index,x,z,width:Math.min(size,map.width-x),height:Math.min(size,map.height-z),eyeX:eye[0],eyeZ:eye[2]});
  });
  return {points:[...byCell.values()],omitted};
}

export const sourceLabels={ecs:'ECS',lua:'Lua',resource:'Resources',platform:'Platform'};
export type SourceGroup=keyof typeof sourceLabels;
export function frameSources(frame:PulseFrame) {
  const merged=new Map(Object.entries(frame.s));
  for (const [label,value] of Object.entries(frame.diagnostics ?? {})) {
    if (Object.keys(sourceLabels).some(k=>label.startsWith(k+'.')) && Number.isFinite(value) && value>=0)
      merged.set(label,value);
  }
  const sources=(Object.keys(sourceLabels) as SourceGroup[]).map(id=>({
    id,values:Object.fromEntries([...merged].filter(([label])=>label.startsWith(id+'.'))),
  }));
  return {all:Object.fromEntries(merged),sources};
}
