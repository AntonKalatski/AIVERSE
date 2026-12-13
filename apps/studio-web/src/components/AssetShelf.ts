import {createContext, useContext, useEffect, useState} from 'react';
import {onNativeEvent} from '../bridge';
import type {DockTree} from '../nestedDock';

export type ShelfMode='closed'|'temporary'|'pinned';
interface Shelf {
  mode:ShelfMode;
  setMode:(next:ShelfMode)=>void;
  inspector:HTMLElement|null;
  entityId:string|null;
}
export const AssetShelf=createContext<Shelf|null>(null);
export const useAssetShelf=()=>useContext(AssetShelf);

export function useBottomShelf(tree:DockTree, workspace:string) {
  const {root}=tree;
  // Custom splits, relocated tabs and floating windows retain normal dock semantics.
  const bottom=root.kind==='split' && root.axis==='vertical' && root.second.kind==='stack' &&
    root.second.id==='dock-bottom' && root.second.tabs.includes('assets') ? root.second : null;
  const key='aiverse.studio.assetShelf.'+workspace;
  const [sticky,setSticky]=useState<Record<string,boolean>>({});
  const [open,setOpen]=useState('');
  let pinned=sticky[key];
  if(pinned===undefined){
    try{pinned=localStorage.getItem(key)==='pinned'}catch{pinned=false}
  }
  const enabled=bottom?.active==='assets';
  const mode:ShelfMode=pinned?'pinned':open===key?'temporary':'closed';
  function setMode(next:ShelfMode){
    setOpen(next==='temporary'?key:'');
    if((next==='pinned')!==pinned){
      setSticky(old=>({...old,[key]:next==='pinned'}));
      try{localStorage.setItem(key,next)}catch{/* session only */}
    }
  }
  useEffect(()=>{if(!enabled)setOpen('')},[enabled,key]);
  useEffect(()=>{
    if(!enabled||mode!=='temporary')return;
    const dismiss=(e:Event)=>{
      if(!(e.target instanceof Element))return;
      const stack=e.target.closest('.nested-stack');
      if(!stack||stack.getAttribute('data-stack')==='dock-bottom'||stack.querySelector('.asset-inspection'))return;
      if(e.target.closest('[role="dialog"],[role="menu"],[data-native-overlay]'))return;
      setOpen('');
    };
    document.addEventListener('click',dismiss,true);
    // In the desktop host Metal is a separate view. Wait for the completed
    // pick so reflow cannot change the coordinates of an in-progress gesture.
    const unsubscribe=onNativeEvent(event=>{
      if(event==='selection.changed')setOpen('');
    });
    return ()=>{
      unsubscribe();
      document.removeEventListener('click',dismiss,true);
    };
  },[enabled,mode]);
  return {bottom,enabled,mode,setMode};
}
