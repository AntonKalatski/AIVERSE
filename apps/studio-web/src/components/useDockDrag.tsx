import {useEffect,useRef,useState} from 'react';
import type {DragEvent,PointerEvent as ReactPointerEvent} from 'react';
import {useLocale,tr} from '../locale';
import {invoke,nativeConnected} from '../bridge';
import {createPanelInput,type PanelInputEvent} from '../ui/panelInput';
import {concealNativeViews,setDockDrag} from '../nativeOverlay';
import {findDockStack,isStudioPanel,panelStack,STUDIO_PANEL_TITLES} from '../nestedDock';
import type {DockTree,StudioPanel} from '../nestedDock';
import {dockTarget,panelBounds,placePanel,windowHandles} from '../dockPlacement';
import type {Box,DockArea,Placement} from '../dockPlacement';

const MIME='application/x-aiverse-studio-tab';
const carriesTab=(e:DragEvent)=>Array.from(e.dataTransfer.types).includes(MIME);
type Options={
  tree:DockTree;
  setTree:(update:(current:DockTree)=>DockTree)=>void;
  onFloat?:(panel:StudioPanel,ifOutside:boolean)=>void;
  onAdopt?:(panel:StudioPanel)=>void;
  onMoved?:(previous:DockTree,next:DockTree)=>void;
  collapsed:boolean;
};
type Preview={body:Box;panel:StudioPanel|null;target:Placement|null;box:Box|null;label:string};
type Point={x:number;y:number};

function measure(body:HTMLElement,point:Point){
  const bounds=body.getBoundingClientRect();
  const areas:DockArea[]=[];
  for(const stack of body.querySelectorAll<HTMLElement>('.nested-stack[data-stack]')){
    const r=stack.getBoundingClientRect();
    const bar=stack.querySelector<HTMLElement>(':scope > .dock-tab-bar');
    const strip=bar?.querySelector<HTMLElement>('.nested-tabs');
    if(!bar||!strip||!r.width||!r.height)continue;
    const tabs=[];
    const rail=strip.getBoundingClientRect();
    const bottom=bar.getBoundingClientRect().bottom;
    if(point.y>=r.top&&point.y<bottom){
      for(const item of strip.querySelectorAll<HTMLElement>('[data-before]')){
        const panel=item.dataset.before;
        const {left,right}=item.getBoundingClientRect();
        if(isStudioPanel(panel))tabs.push({panel,left,right});
      }
    }
    areas.push({id:stack.dataset.stack!,left:r.left,top:r.top,width:r.width,height:r.height,
      barBottom:bottom,stripLeft:rail.left,stripRight:rail.right,tabs});
  }
  return {bounds,areas,target:dockTarget(bounds,areas,point.x,point.y)};
}

function describe(tree:DockTree,target:Placement,locale:ReturnType<typeof useLocale>){
  if(target.kind==='workspace')return tr(locale,'Window')+' · '+tr(locale,target.edge);
  if(target.kind==='split')return tr(locale,'Split')+' · '+tr(locale,target.edge);
  if(target.kind==='insert')return target.before?tr(locale,'Before')+' '+STUDIO_PANEL_TITLES[target.before]:tr(locale,'Last tab');
  const active=findDockStack(tree,target.stack)?.active;
  return active?tr(locale,'Tab with')+' '+STUDIO_PANEL_TITLES[active]:tr(locale,'Add tab');
}

function relative(box:Box,body:Box){
  return {left:box.left-body.left,top:box.top-body.top,width:box.width,height:box.height};
}

export function DockPreview({preview}:{preview:Preview}){
  const {body,target,box,panel,label}=preview;
  return <div className="dock-preview" data-native-overlay="" aria-hidden="true">
    {box&&<div className="dock-preview-area" style={relative(box,body)}>
      <span>{panel&&<strong>{STUDIO_PANEL_TITLES[panel]}</strong>}{label}</span>
    </div>}
    {target?.kind==='insert'&&<div className="dock-insertion" style={relative(target.marker,body)}/>}
    {Object.entries(windowHandles(body)).map(([edge,rect])=>
      <div key={edge} className="dock-window-handle" data-edge={edge}
        data-active={target?.kind==='workspace'&&target.edge===edge||undefined} style={relative(rect,body)}/>)}
  </div>;
}

function scrollStrip(body:HTMLElement,{x,y}:Point){
  for(const strip of body.querySelectorAll<HTMLElement>('.nested-tabs')){
    if(strip.scrollWidth<=strip.clientWidth)continue;
    const r=strip.getBoundingClientRect();
    if(y<r.top||y>=r.bottom||x<r.left||x>=r.right)continue;
    const start=strip.scrollLeft;
    const margin=Math.min(24,r.width/4);
    if(x<r.left+margin)strip.scrollLeft-=9;
    else if(x>r.right-margin)strip.scrollLeft+=9;
    return start!==strip.scrollLeft;
  }
  return false;
}

/** One placement path for InputFlow gestures, browser DnD and incoming tab transfers. */
export function useDockDrag({tree,setTree,onFloat,onAdopt,onMoved,collapsed}:Options){
  const locale=useLocale();
  const bodyRef=useRef<HTMLDivElement>(null);
  const source=useRef<StudioPanel|null>(null);
  const [preview,setPreview]=useState<Preview|null>(null);
  const latest=useRef('');
  const scroll=useRef(0);
  const expiry=useRef(0);
  const handler=useRef<((events:PanelInputEvent[])=>void)|null>(null);
  function clear(){
    window.cancelAnimationFrame(scroll.current);
    window.clearTimeout(expiry.current);
    scroll.current=0;
    source.current=null;
    latest.current='';
    setPreview(null);
    setDockDrag(false);
    handler.current=null;
  }
  const [input]=useState(()=>createPanelInput(invoke,{
    panel:'workspace',viewport:'dock-tabs',gestureOnly:true,
    onCancel:clear,onEvents:events=>handler.current?.(events)
  }));
  useEffect(()=>{
    const cancel=()=>{if(handler.current)input.cancel();else clear()};
    window.addEventListener('blur',cancel);
    return ()=>{window.removeEventListener('blur',cancel);cancel()};
  },[input,tree.root]);
  function track(point:Point){
    const body=bodyRef.current;
    if(!body)return;
    const panel=source.current;
    const {bounds,areas,target}=measure(body,point);
    window.cancelAnimationFrame(scroll.current);
    if(target?.kind==='insert'){
      scroll.current=requestAnimationFrame(()=>{if(scrollStrip(body,point))track(point)});
    }
    const key=JSON.stringify([panel,target,bounds.width,bounds.height]);
    if(latest.current===key)return;
    if(!latest.current)concealNativeViews();
    latest.current=key;
    let box:Box|null=null;
    if(target&&panel){
      const next=placePanel(tree,panel,target);
      if(next!==tree)box=panelBounds(next,panel,bounds,collapsed);
    }else if(target){
      box=target.kind==='workspace'?bounds:areas.find(a=>a.id===target.stack)??null;
    }
    setPreview({body:bounds,panel,target,box,label:target?describe(tree,target,locale):''});
  }
  function finish(panel:StudioPanel,point:Point){
    const body=bodyRef.current;
    const target=body&&measure(body,point).target;
    clear();
    if(!target){
      // A slight overshoot while aiming for a window edge should be harmless.
      if(point.x< -12||point.y< -12||point.x>window.innerWidth+12||point.y>window.innerHeight+12)
        onFloat?.(panel,true);
      return;
    }
    const next=placePanel(tree,panel,target);
    if(next===tree||!panelStack(next,panel))return;
    setTree(current=>current===tree?next:placePanel(current,panel,target));
    if(!panelStack(tree,panel))onAdopt?.(panel);
    else onMoved?.(tree,next);
  }
  const native=nativeConnected();
  function beginDrag(event:ReactPointerEvent<HTMLElement>,panel:StudioPanel,activate:()=>void){
    if(!native||event.button!==0||!event.isPrimary)return;
    event.preventDefault();
    event.currentTarget.querySelector<HTMLElement>('[role="tab"]')?.focus({preventScroll:true});
    input.captureWidget(event.currentTarget,event.nativeEvent);
    handler.current=events=>{
      for(const event of events){
        if(event.kind==='cancel'||event.kind==='dragCancel'){input.cancel();return}
        if(event.kind==='select'){clear();activate();return}
        if(event.kind==='dragStart')source.current=panel;
        if(event.kind==='drag'&&source.current)track(event);
        if(event.kind==='dragEnd'&&source.current){finish(panel,event);return}
      }
    };
  }
  // Browser preview has no host. Use the platform tab drag lifecycle, including
  // its native Escape cancellation, rather than a second pointer recognizer.
  function startTransfer(event:DragEvent<HTMLElement>,panel:StudioPanel){
    if(native){event.preventDefault();return}
    source.current=panel;
    event.dataTransfer.effectAllowed='move';
    event.dataTransfer.setData(MIME,panel);
    event.dataTransfer.setData('text/plain','aiverse-panel:'+panel);
  }
  const transfer={
    onDragOverCapture:(event:DragEvent<HTMLElement>)=>{
      if(!carriesTab(event))return;
      event.preventDefault();event.stopPropagation();
      event.dataTransfer.dropEffect='move';
      track({x:event.clientX,y:event.clientY});
      window.clearTimeout(expiry.current);
      if(!source.current)expiry.current=window.setTimeout(clear,450);
    },
    onDropCapture:(event:DragEvent<HTMLElement>)=>{
      if(!carriesTab(event))return;
      event.preventDefault();event.stopPropagation();
      const panel=event.dataTransfer.getData(MIME);
      if(isStudioPanel(panel))finish(panel,{x:event.clientX,y:event.clientY});
      else clear();
    },
    onDragEnd:clear
  };
  return {bodyRef,preview,beginDrag,startTransfer,transfer};
}
