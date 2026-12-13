import {useEffect,useRef,useState,type PointerEvent} from 'react';
import {invoke,nativeConnected} from '../bridge';
import {createPanelInput} from './panelInput';

type Range={
  preview:(delta:number)=>void;
  finish:(delta:number|null)=>void;
};
type Active={update:(point:{x:number;y:number},end:boolean)=>void;cancel:()=>void};

/** Capture once, preview at display rate, persist only the final position. */
export function useSplitter(owner:string,axis:'x'|'y',start:(handle:HTMLElement)=>Range|null){
  const active=useRef<Active|null>(null);
  const [input]=useState(()=>createPanelInput(invoke,{
    panel:'workspace',viewport:'divider-'+owner,gestureOnly:true,latestPosition:true,
    onCancel:()=>active.current?.cancel(),
    // A chord can abort the gesture before the host's drag threshold.
    onPending:pending=>{if(!pending&&!input.capturing)active.current?.cancel()},
    onEvents:events=>{
      for(const event of events){
        if(event.kind==='cancel'||event.kind==='dragCancel'){input.cancel();return}
        if(event.kind==='drag'||event.kind==='dragEnd')active.current?.update(event,event.kind==='dragEnd');
        if(event.kind==='select')active.current?.cancel();
      }
    }
  }));
  useEffect(()=>()=>{if(active.current)input.cancel()},[input,owner,axis]);
  return (e:PointerEvent<HTMLDivElement>)=>{
    if(!e.isPrimary||e.button!==0||document.documentElement.dataset.splitter)return;
    const handle=e.currentTarget;
    const initial=start(handle);
    if(!initial)return;
    const range=initial;
    e.preventDefault();
    const origin=axis==='x'?e.clientX:e.clientY;
    let frame=0,delta=0;
    function finish(value:number|null){
      cancelAnimationFrame(frame);
      active.current=null;
      delete document.documentElement.dataset.splitter;
      delete handle.dataset.resizing;
      range.finish(value);
    }
    function update(point:{x:number;y:number},end:boolean){
      delta=point[axis]-origin;
      if(end){finish(delta);return}
      if(!frame)frame=requestAnimationFrame(()=>{frame=0;range.preview(delta)});
    }
    input.captureWidget(handle,e.nativeEvent,nativeConnected()?undefined:event=>{
      if(event.type!=='pointerdown')update({x:event.clientX,y:event.clientY},event.type==='pointerup');
    });
    document.documentElement.dataset.splitter=axis;
    handle.dataset.resizing='true';
    active.current={update,cancel:()=>finish(null)};
  };
}
