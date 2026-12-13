import {useEffect,useRef,useState,type PointerEvent} from 'react';
import {invoke,nativeConnected} from '../bridge';
import {createPanelInput,type PanelInputEvent} from './panelInput';

type Target={accepts:(source:string)=>boolean;assign:(value:string,source:string)=>void};
const targets=new WeakMap<Element,Target>();
export function referenceTarget(target:Target){
  return (element:HTMLElement|null)=>{if(element)targets.set(element,target)};
}
type Gesture={
  source:string;
  value:string;
  select:()=>void;
  start?:()=>void;
  over?:(target:Element|null,x:number,y:number,end:boolean)=>void;
  clear?:()=>void;
};

/** Keep a same-window transfer in the panel host when dragging across a
 * native Scene. WebKit's OS drag session can consume the release over Metal. */
export function useReferenceDrag(owner:string,project:string|undefined){
  const gesture=useRef<Gesture|null>(null);
  const marker=useRef<HTMLElement|null>(null);
  function clear(){
    if(marker.current)delete marker.current.dataset.receiving;
    marker.current=null;
    if(gesture.current){
      gesture.current.clear?.();
      gesture.current=null;
      delete document.documentElement.dataset.referenceDrag;
    }
  }
  function handle(event:PanelInputEvent){
    const item=gesture.current;
    if(!item)return;
    if(event.kind==='cancel'||event.kind==='dragCancel'){input.cancel();return}
    if(event.kind==='select'){clear();item.select();return}
    if(event.kind==='dragStart'){
      item.start?.();
      document.documentElement.dataset.referenceDrag=owner;
      return;
    }
    const end=event.kind==='dragEnd';
    if(!end&&event.kind!=='drag')return;
    const element=document.elementFromPoint(event.x,event.y);
    const field=element?.closest<HTMLElement>('[data-reference-target]');
    const target=field&&targets.get(field);
    if(marker.current)delete marker.current.dataset.receiving;
    marker.current=null;
    if(field&&target?.accepts(item.source)){
      if(end)target.assign(item.value,item.source);
      else{marker.current=field;field.dataset.receiving='true'}
    }else item.over?.(element,event.x,event.y,end);
    if(end)clear();
  }
  const [input]=useState(()=>createPanelInput(invoke,{
    panel:owner,viewport:'references',gestureOnly:true,latestPosition:true,
    onPending:pending=>{if(!pending&&!input.capturing)clear()},
    onCancel:clear,onEvents:events=>events.forEach(handle)
  }));
  useEffect(()=>()=>{if(gesture.current)input.cancel()},[project,input]);
  return (event:PointerEvent<HTMLElement>,item:Gesture)=>{
    if(!nativeConnected()||!event.isPrimary||event.button!==0)return;
    event.preventDefault();
    event.currentTarget.focus({preventScroll:true});
    input.captureWidget(event.currentTarget,event.nativeEvent);
    gesture.current=item;
  };
}
