import {safeAssetPath} from './assetTree.ts';
import type {ReferenceLocation} from './referenceLogic';

export type RevealMode='inspect'|'asset'|'project'|'folder';
export function readAssetReveal(raw:unknown){
  if(typeof raw!=='string')return;
  // Legacy palette requests are plain content paths. Control characters cannot occur in them.
  const [mode,path]=raw.includes('\n')?raw.split('\n',2):['inspect',raw];
  if(mode!=='inspect'&&mode!=='asset'&&mode!=='project'&&mode!=='folder')return;
  const valid=safeAssetPath(path);
  if(valid)return {mode:mode as RevealMode,path:valid};
}

// A detached panel has its own document. Keep the request until its owner mounts.
export function revealProjectAsset(project:string,path:string,mode:RevealMode='inspect'){
  if(!project||!safeAssetPath(path))return;
  const raw=mode==='inspect'?path:mode+'\n'+path;
  localStorage.setItem('studio.assetToReveal:'+project,raw);
  window.dispatchEvent(new CustomEvent('studio:reveal-asset',{detail:{project,path,raw}}));
}

export function locateReference(project:string,{target,path}:ReferenceLocation){
  if(!project)return;
  if(target==='material'){
    localStorage.setItem('studio.materialToOpen:'+project,'name:'+path);
    window.dispatchEvent(new CustomEvent('studio:show-panel',{detail:'materials'}));
    window.dispatchEvent(new Event('studio:open-material'));
  }else{
    revealProjectAsset(project,path,target);
    window.dispatchEvent(new CustomEvent('studio:show-panel',{detail:'assets'}));
  }
}
