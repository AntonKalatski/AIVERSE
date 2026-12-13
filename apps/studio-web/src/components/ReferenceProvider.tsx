import {createContext,useContext,useEffect,useMemo,useState,type ReactNode} from 'react';
import {invoke,onNativeEvent} from '../bridge';
import {assetParent} from '../assetTree';
import type {StudioAssetList,StudioMaterialLibrary} from '../types';
import {forgetThumbnails} from './AssetThumb';

// One lazy read per project revision, shared by every mounted reference field.
function referenceSource(project:string){
  let assets:Promise<StudioAssetList>|undefined;
  let materials:Promise<StudioMaterialLibrary>|undefined;
  const folders=new Map<string,Promise<Set<string>>>();
  return {
    project,
    assets:()=>assets??=invoke('studio.assets',{}).catch(error=>{assets=undefined;throw error}),
    materials:()=>materials??=invoke('studio.materials',{}).catch(error=>{materials=undefined;throw error}),
    async hasProjectFile(path:string){
      const folder=assetParent(path);
      if(!folders.has(folder))folders.set(folder,invoke('studio.projectDirectory',{expectedProject:project,folder})
        .then(({entries})=>new Set(entries.filter(row=>!row.directory).map(row=>row.name)))
        .catch(error=>{folders.delete(folder);throw error}));
      return (await folders.get(folder)!).has(path.slice(folder.length+1));
    }
  };
}
const Source=createContext(referenceSource(''));
export const useReferenceSource=()=>useContext(Source);

export function ReferenceProvider({project,children}:{project:string;children:ReactNode}){
  const [revision,setRevision]=useState(0);
  useEffect(()=>{
    const refresh=()=>{forgetThumbnails();setRevision(n=>n+1)};
    const off=onNativeEvent(event=>{
      if(event==='workspace.changed'||event==='assets.changed'||event==='ui.assetsChanged')refresh();
    });
    window.addEventListener('studio:assets-changed',refresh);
    return ()=>{off();window.removeEventListener('studio:assets-changed',refresh)};
  },[]);
  const source=useMemo(()=>referenceSource(project),[project,revision]);
  return <Source.Provider value={source}>{children}</Source.Provider>;
}

export function useMaterialFiles(enabled:boolean){
  const source=useReferenceSource();
  const [files,setFiles]=useState<Map<string,StudioMaterialLibrary['library'][string]>>();
  useEffect(()=>{
    let live=true;
    setFiles(undefined);
    if(enabled)void source.materials().then(({files,library})=>{
      if(!live)return;
      const byPath=new Map<string,StudioMaterialLibrary['library'][string]>();
      for(const [name,path] of Object.entries(files??{})){
        if(Object.hasOwn(library,name))byPath.set(path,library[name]);
      }
      setFiles(byPath);
    }).catch(()=>{ /* Keep the normal file icon when the library is unavailable. */ });
    return ()=>{live=false};
  },[source,enabled]);
  return files;
}
