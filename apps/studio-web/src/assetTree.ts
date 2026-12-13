// UI-only presentation model of paths RELATIVE TO project/content.
// Native StudioContentDirectory scans the directory safely; UI never reads
// arbitrary paths, invents thumbnails or modifies project assets.
import type { StudioAsset } from './types';

export type AssetKind = 'image' | 'model' | 'audio' | 'material' | 'code' | 'document';
export interface AssetFolder { path: string; name: string; count: number; depth: number }

const IMAGE = new Set(['png','jpg','jpeg','webp','tga','dds','ktx','ktx2','bmp','hdr','exr']);
const MODEL = new Set(['obj','fbx','glb','gltf','mesh','usd','usdz']);
const AUDIO = new Set(['wav','ogg','mp3','flac','aiff']);
const CODE = new Set(['json','lua','ts','tsx','js','jsx','cpp','h','hpp','glsl','hlsl','metal','shader','css']);

export function safeAssetPath(path: string): string | null {
  if(typeof path !== 'string' || !path || path.length>1024 || path.startsWith('/') ||
     /^[a-zA-Z]:/.test(path))return null;
  const normalized=path.replaceAll('\\','/');
  const parts=normalized.split('/');
  if(parts.some(segment=>!segment || segment==='.' || segment==='..' ||
      /[\u0000-\u001f]/.test(segment)))return null;
  return parts.join('/');
}
export function assetKind(path: string): AssetKind {
  if(path.endsWith('.material.json'))return 'material';
  const ext=path.split('.').pop()?.toLowerCase()??'';
  if(IMAGE.has(ext))return 'image';
  if(MODEL.has(ext))return 'model';
  if(AUDIO.has(ext))return 'audio';
  if(CODE.has(ext))return 'code';
  return 'document';
}
export function assetFileName(path:string):string {return path.slice(path.lastIndexOf('/')+1);}
export function assetDisplayName(path:string):string {
  const name=assetFileName(path);
  if(!name.endsWith('.material.json'))return name;
  return name.replace(/(?:%[89a-f][0-9a-f])+/gi, bytes=>{
    try { return decodeURIComponent(bytes); } catch { return bytes; }
  });
}
export function matchesAssetSearch(path:string,query:string):boolean {
  return path.toLowerCase().includes(query) ||
    (path.endsWith('.material.json') && assetDisplayName(path).toLowerCase().includes(query));
}
export function assetParent(path:string):string {
  const index=path.lastIndexOf('/');
  return index<0?'':path.slice(0,index);
}
export function assetFolders(files:readonly StudioAsset[]):AssetFolder[] {
  const counts=new Map<string,number>();
  for(const asset of files) {
    const path=safeAssetPath(asset.path);
    if(!path)continue;
    const segments=path.split('/');
    for(let depth=1;depth<segments.length;depth++){
      const key=segments.slice(0,depth).join('/');
      counts.set(key,(counts.get(key)??0)+1);
    }
  }
  return [...counts.entries()].map(([path,count])=>({
    path,name:assetFileName(path),count,depth:path.split('/').length-1
  })).sort((a,b)=>a.path.localeCompare(b.path));
}
export function childFolders(folders:readonly AssetFolder[],parent:string):AssetFolder[] {
  return folders.filter(folder=>assetParent(folder.path)===parent);
}
export function visibleAssetFiles(files:readonly StudioAsset[],parent:string,search:string):StudioAsset[]{
  const query=search.trim().toLowerCase();
  return files.flatMap(asset=>{
    const path=safeAssetPath(asset.path);
    if(!path)return [];
    if(query ? !matchesAssetSearch(path,query) : assetParent(path)!==parent)return [];
    return [{...asset,path}];
  }).sort((a,b)=>a.path.localeCompare(b.path));
}
export function assetBreadcrumbs(parent:string):Array<{name:string;path:string}> {
  const result=[{name:'content',path:''}];
  if(!parent)return result;
  const parts=parent.split('/');
  parts.forEach((name,index)=>result.push({name,path:parts.slice(0,index+1).join('/')}));
  return result;
}

// Preserve the first selection as the range anchor even if the range is reversed.
export type FolderSelection = { paths: string[]; anchor: string };
export type SelectionIntent = 'replace'|'range'|'extend'|'toggle';
export function selectFolders(current:FolderSelection, path:string, order:readonly string[], intent:SelectionIntent):FolderSelection {
  const end=order.indexOf(path);
  if(end<0)return current;
  const start=order.indexOf(current.anchor);
  if((intent==='range'||intent==='extend') && start>=0){
    const range=order.slice(Math.min(start,end),Math.max(start,end)+1);
    return {anchor:current.anchor,paths:intent==='range'?range:[...new Set([...current.paths,...range])]};
  }
  if(intent==='toggle'){
    const paths=current.paths.includes(path)?current.paths.filter(p=>p!==path):[...current.paths,path];
    return {paths,anchor:path};
  }
  return {paths:[path],anchor:path};
}

// Walk ancestors instead of matching textual prefixes or scanning the catalog per folder.
export function folderUnion(files:readonly StudioAsset[],paths:readonly string[],search:string):StudioAsset[]{
  const roots=new Set(paths),query=search.trim().toLowerCase();
  const result=new Map<string,StudioAsset>();
  for(const file of files){
    const path=safeAssetPath(file.path);
    if(!path||(query&&!matchesAssetSearch(path,query)))continue;
    let parent=assetParent(path);
    while(parent&&!roots.has(parent))parent=assetParent(parent);
    if(roots.has(parent))result.set(path,{...file,path});
  }
  return [...result.values()].sort((a,b)=>a.path.localeCompare(b.path));
}
