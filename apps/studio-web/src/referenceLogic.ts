import {assetFileName,safeAssetPath} from './assetTree.ts';
import type {StudioAsset,StudioInspectorComponent,StudioMaterialLibrary} from './types.ts';

export const contentPath=(text:string)=>{
  const path=text.trim().replace(/^aiverse-asset:/,'').replaceAll('\\','/');
  return safeAssetPath(path.startsWith('content/')?path.slice(8):path);
};
export const compatibleMesh=(file:StudioAsset)=>/\.(?:glb|gltf|obj)$/i.test(file.path);

/** Never guess between two same-named files or infer material IDs from file names. */
export function projectFile(files:readonly StudioAsset[],text:string){
  const path=contentPath(text);
  if(!path)return;
  const exact=files.find(file=>file.path===path||file.guid===path);
  if(exact||path.includes('/'))return exact;
  const matches=files.filter(file=>assetFileName(file.path)===path);
  return matches.length===1?matches[0]:undefined;
}
export function materialId(data:StudioMaterialLibrary,text:string,fromFile=false){
  if(!fromFile&&Object.hasOwn(data.library,text))return text;
  const path=contentPath(text);
  if(!path)return;
  const names=Object.entries(data.files??{}).filter(([name,file])=>
    Object.hasOwn(data.library,name)&&contentPath(file)===path);
  return names.length===1?names[0][0]:undefined;
}
export function rendererReference(components:StudioInspectorComponent[],key:string){
  const fields=components.find(c=>c.id==='MeshRenderer')?.properties??[];
  const exact=fields.find(field=>field.key===key);
  if(exact?.reference&&typeof exact.value==='string'&&exact.value)return exact.value;
  if(!key.startsWith('material:'))return;
  const materials=fields.filter(field=>field.reference==='material');
  const fallback=materials.find(f=>f.key==='material:*')??(materials.length===1?materials[0]:undefined);
  if(typeof fallback?.value==='string'&&fallback.value)return fallback.value;
}

export type ReferenceLocation={target:'asset'|'project'|'material'|'folder';path:string};
export function projectMesh(value:string){
  const path=safeAssetPath(value);
  return path?.startsWith('models/')&&/\.(glb|gltf|obj)$/i.test(path)?path:undefined;
}

/** Stored references are exact. A unique basename is only useful during explicit paste. */
export function referenceLocation(value:string,files:readonly StudioAsset[],materials?:StudioMaterialLibrary):ReferenceLocation|undefined{
  if(!value)return;
  if(materials){
    if(!Object.hasOwn(materials.library,value))return;
    const source=materials.files?.[value];
    if(!source)return {target:'material',path:value};
    if(!source.startsWith('content/'))return;
    const path=contentPath(source);
    if(path)return {target:'asset',path};
    return;
  }
  const path=contentPath(value);
  if(!path)return;
  const file=files.find(item=>item.guid===value)??files.find(item=>item.path===path);
  if(file&&safeAssetPath(file.path))return {target:'asset',path:file.path};
}

/** A color swatch can use one unambiguous sRGB map, including repeated triplanar samples. */
export function swatchTexture(data:StudioMaterialLibrary['library'][string]){
  if(typeof data.texture==='string'&&data.texture)return safeAssetPath(data.texture);
  const graph=data.shaderGraph;
  if(!graph||typeof graph!=='object'||!('nodes' in graph)||!Array.isArray(graph.nodes))return;
  const colors=new Set<string>();
  for(const node of graph.nodes){
    if(node?.op==='sampleTexture'&&node.srgb===true&&typeof node.texture==='string')colors.add(node.texture);
  }
  if(colors.size===1)return safeAssetPath([...colors][0]);
}
