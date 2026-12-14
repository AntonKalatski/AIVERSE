import {useSplitter} from '../ui/useSplitter';
import { useEffect, useRef, useState } from 'react';
import {useAssetShelf} from './AssetShelf';
import {useLocale,tr} from '../locale';
import {StudioIconButton} from '../ui';
import { Pin,PinOff,ChevronDown,ChevronUp,AppWindow, Columns2, Maximize2, Minimize2, MoreVertical, Plus, Rows2, X } from 'lucide-react';
import { StudioContextMenu, type StudioMenuItem } from '../ui';
import type { Dispatch, DragEvent, PointerEvent as ReactPointerEvent, KeyboardEvent as ReactKeyboardEvent, ReactNode, SetStateAction } from 'react';
import { DockPreview, useDockDrag } from './useDockDrag';
import {
  STUDIO_PANEL_TITLES, STUDIO_PANEL_HOME, availableStudioPanels, activateTab, closeTab, defaultDockTree, dockStacks,
  moveTab, panelStack, reopenTab, retainsExpandedStack, resizeDockSplit, splitDockStack
} from '../nestedDock';
import type { DockEdge, DockNode, DockSplit, DockStack, DockTree, StudioPanel } from '../nestedDock';
import {nativeConnected, nativeWindowAction} from '../bridge';
import { PluginTabMark } from './ExtensionSlot';
import './NestedDockWorkspace.css';

type DockUpdate = Dispatch<SetStateAction<DockTree>>;
interface Properties {
  tree: DockTree;
  setTree: DockUpdate;
  renderPanel: (panel: StudioPanel) => ReactNode;
  onMoved?:(previous:DockTree,next:DockTree)=>void;
  /** Undock into an OS window. ifOutside: a tab drag ended outside every drop target. */
  onFloat?: (panel: StudioPanel, ifOutside: boolean) => void;
  /** A tab dragged in from another Studio window was dropped here. */
  onAdopt?: (panel: StudioPanel) => void;
  /** Floating window: move a tab back into the main window. */
  onDockBack?: (panel: StudioPanel) => void;
  /** Floating window: no layout toolbar. */
  compact?: boolean;
}
interface BranchProperties extends Properties {
  node: DockNode;
  dragging: StudioPanel | null;
  stacks: DockStack[];
  maximized: string | null;
  toggleMaximize: (stack: DockStack, panel: StudioPanel) => void;
  beginDrag:(event:ReactPointerEvent<HTMLElement>,panel:StudioPanel,activate:()=>void)=>void;
  startTransfer:(event:DragEvent<HTMLElement>,panel:StudioPanel)=>void;
}
// The modeling graph owns its unsaved draft and undo history until its tab closes.
function ModelingTab({active,renderPanel}:{active:boolean;renderPanel:Properties['renderPanel']}){
  const [visited,setVisited]=useState(active);
  useEffect(()=>{if(active)setVisited(true);},[active]);
  if(!active&&!visited)return null;
  return <div style={{display:active?'contents':'none'}}>{renderPanel('modeling')}</div>;
}

function DockTabs({node,setTree,renderPanel,dragging,stacks,onFloat,onDockBack,
                   beginDrag,startTransfer,maximized,toggleMaximize}: BranchProperties & { node: DockStack }) {
  const shelf=useAssetShelf();
  const locale=useLocale();
  const bottom=shelf&&node.id==='dock-bottom'&&node.active==='assets'&&!maximized?shelf:null;
  const collapsed=bottom?.mode==='closed';
  const backgroundClick=useRef<{panel:StudioPanel;at:number}|null>(null);
  const clickedRecently=(panel:StudioPanel)=>backgroundClick.current?.panel===panel&&Date.now()-backgroundClick.current.at<1500;
  function activate(panel:StudioPanel){
    if(shelf&&node.id==='dock-bottom'&&panel==='assets'&&shelf.mode!=='pinned')
      shelf.setMode(bottom?.mode==='temporary'?'closed':'temporary');
    setTree(t=>activateTab(t,node.id,panel));
  }
  const [menu, setMenu] = useState<{ x: number; y: number; panel: StudioPanel; opener?: HTMLElement } | null>(null);
  const stackRef = useRef<HTMLElement>(null);
  useEffect(() => {
    const stack = stackRef.current;
    if (!stack) return;
    // Keep fixed menus and GPU overlays in window coordinates while docks resize.
    const observer = new ResizeObserver(([entry]) => {
      stack.toggleAttribute('data-narrow', entry.contentRect.width < 490);
    });
    observer.observe(stack);
    return () => observer.disconnect();
  }, []);
  // Unity-style dock menu (also on tab right-click): close, split, move to another area.
  const dockMenu = (panel: StudioPanel): StudioMenuItem[] => {
    const many = node.tabs.length > 1;
    const split = (edge: DockEdge, label: string, icon: ReactNode, separator = false): StudioMenuItem =>
      ({ id: 'split-' + edge, label, icon, separator, disabled: !many,
         onSelect: () => setTree(t => splitDockStack(t, panel, node.id, edge)) });
    return [
      {id:'maximize',label:nativeConnected()&&stacks.length===1?'Maximize / Restore window':maximized===node.id?'Restore':'Maximize',
        icon:maximized===node.id?<Minimize2 size={13}/>:<Maximize2 size={13}/>,
        onSelect:()=>toggleMaximize(node,panel)},
      ...(onFloat ? [{ id: 'float', label: 'Open in New Window', icon: <AppWindow size={13}/>,
        onSelect: () => onFloat(panel, false) } as StudioMenuItem] : []),
      ...(onDockBack ? [{ id: 'dock-back', label: 'Move to Main Window', icon: <AppWindow size={13}/>,
        onSelect: () => onDockBack(panel) } as StudioMenuItem] : []),
      { id: 'close', label: 'Close ' + STUDIO_PANEL_TITLES[panel], icon: <X size={13}/>, onSelect: () => setTree(t => closeTab(t, panel)) },
      { id: 'add', label: 'Add Tab', icon: <Plus size={13}/>, separator: true, onSelect: () => {},
        children: availableStudioPanels().filter(candidate => !node.tabs.includes(candidate))
          .map(candidate => ({ id: candidate, label: STUDIO_PANEL_TITLES[candidate], onSelect: () => setTree(t => moveTab(t, candidate, node.id)) }))
          .sort((a, b) => a.label.localeCompare(b.label)) },
      split('right', 'Split Right', <Columns2 size={13}/>, true),
      split('left', 'Split Left', <Columns2 size={13}/>),
      split('bottom', 'Split Down', <Rows2 size={13}/>),
      split('top', 'Split Up', <Rows2 size={13}/>),
      ...stacks.filter(stack => stack.id !== node.id).map((stack, index) => ({
        id: 'move-' + stack.id, separator: index === 0,
        label: 'Move to ' + (stack.active ? STUDIO_PANEL_TITLES[stack.active] + ' area' : 'empty area'),
        onSelect: () => setTree(t => moveTab(t, panel, stack.id)) })),
    ];
  };
  const selectWithKeyboard = (event: ReactKeyboardEvent<HTMLElement>, panel: StudioPanel) => {
    if (event.key === 'ContextMenu' || (event.shiftKey && event.key === 'F10')) {
      event.preventDefault();
      event.stopPropagation();
      const opener = event.currentTarget;
      const rect = opener.getBoundingClientRect();
      setMenu({ x: rect.left, y: rect.bottom, panel, opener });
      return;
    }
    const index = node.tabs.indexOf(panel);
    const count = node.tabs.length;
    let next: number;
    switch (event.key) {
      case 'ArrowRight': next = (index + 1) % count; break;
      case 'ArrowLeft': next = (index + count - 1) % count; break;
      case 'Home': next = 0; break;
      case 'End': next = count - 1; break;
      case 'Enter': case ' ': next = index; break;
      default: return;
    }
    event.preventDefault();
    event.stopPropagation();
    event.currentTarget.closest('[role="tablist"]')?.querySelectorAll<HTMLElement>('[role="tab"]')[next]?.focus();
    activate(node.tabs[next]);
  };
  return <section ref={stackRef} className="nested-stack" aria-label={'Dock '+node.id} data-stack={node.id} data-shelf={bottom?.mode} data-maximized={maximized===node.id||undefined}>
    <div className="dock-tab-bar">
    <div className="nested-tabs" role="tablist" aria-label={'Tabs '+node.id}
      onWheel={event=>{if(Math.abs(event.deltaY)>Math.abs(event.deltaX))event.currentTarget.scrollLeft+=event.deltaY;}}>
      {node.tabs.map(panel => <div key={panel} className={'nested-tab'+(node.active===panel?' nested-active':'')}
        data-before={panel} data-dragging={dragging===panel||undefined}
        draggable={!nativeConnected()} onDragStart={event=>startTransfer(event,panel)}
        ref={node.active===panel ? revealTab : undefined}
        onMouseDown={event=>{
          // Middle click closes the tab. preventDefault stops the browser autoscroll cursor.
          if(event.button!==1)return;
          event.preventDefault();
          event.stopPropagation();
          setTree(t=>closeTab(t,panel));
        }}
        onAuxClick={event=>{if(event.button===1)event.preventDefault();}}
        onPointerDown={event=>beginDrag(event,panel,()=>{if(!clickedRecently(panel))activate(panel)})}
        onContextMenu={event=>{event.preventDefault();setMenu({x:event.clientX,y:event.clientY,panel});}}>
        <span role="tab" aria-selected={node.active===panel&&!collapsed} tabIndex={node.active === panel ? 0 : -1}
          onClick={event=>{
            // InputFlow resolves pointer selection. A window without focus (an agent's background click) gets
            // its panel input refused by the host, so the plain click selects the tab there; a later InputFlow
            // select for the same press is then ignored.
            if(!nativeConnected()||event.detail===0)activate(panel);
            else if(!document.hasFocus()&&node.active!==panel){backgroundClick.current={panel,at:Date.now()};activate(panel);}
          }}
          onKeyDown={event => selectWithKeyboard(event, panel)}>{STUDIO_PANEL_TITLES[panel]}<PluginTabMark panel={panel}/></span>
        <button className="nested-tab-close" tabIndex={node.active === panel ? 0 : -1} title={'Close '+STUDIO_PANEL_TITLES[panel]}
          aria-label={'Close '+STUDIO_PANEL_TITLES[panel]} onPointerDown={event=>event.stopPropagation()}
          onClick={()=>setTree(t=>closeTab(t,panel))}>×</button>
      </div>)}
    </div>
      {bottom&&<>
        <StudioIconButton size="sm" variant="ghost" aria-label={tr(locale,bottom.mode==='pinned'?'Unpin assets':'Pin assets')}
          title={tr(locale,bottom.mode==='pinned'?'Unpin assets':'Pin assets')} aria-pressed={bottom.mode==='pinned'}
          icon={bottom.mode==='pinned'?<PinOff size={14}/>:<Pin size={14}/>}
          onClick={()=>bottom.setMode(bottom.mode==='pinned'?'temporary':'pinned')}/>
        <StudioIconButton size="sm" variant="ghost" aria-label={tr(locale,collapsed?'Show assets':'Hide assets')}
          aria-expanded={!collapsed} icon={collapsed?<ChevronUp size={14}/>:<ChevronDown size={14}/>}
          onClick={()=>bottom.setMode(collapsed?'temporary':'closed')}/>
      </>}
      {node.active && <button type="button" className="nested-stack-menu" draggable={false}
        aria-label="Dock area menu" title="Dock area menu"
        onClick={event=>{const r=event.currentTarget.getBoundingClientRect();
          setMenu({x:r.right-180,y:r.bottom+2,panel:node.active!});}}><MoreVertical size={13}/></button>}
    </div>
    {menu && <StudioContextMenu x={menu.x} y={menu.y} label="Dock actions"
      items={dockMenu(menu.panel)} onClose={()=>{setMenu(null);menu.opener?.focus({preventScroll:true});}}/>}
    <div className="nested-stack-body studio-page" data-panel={node.active} role="tabpanel" aria-label={node.active ? STUDIO_PANEL_TITLES[node.active] : 'Empty dock'}>
      {node.tabs.includes('modeling')&&<ModelingTab active={node.active==='modeling'} renderPanel={renderPanel}/>}
      {node.active ? node.active!=='modeling'&&renderPanel(node.active) : <div className="nested-empty">Drop a panel here</div>}
    </div>
  </section>;
}
function DockSplitNode({node,...shared}:BranchProperties & {node:DockSplit}){
  const {setTree}=shared;
  const horizontal=node.axis==='horizontal';
  const adjust=(ratio:number)=>setTree(t=>resizeDockSplit(t,node.id,ratio));
  const resize=useSplitter(node.id,horizontal?'x':'y',handle=>{
    const container=handle.parentElement!;
    const span=horizontal?container.clientWidth-handle.offsetWidth:container.clientHeight-handle.offsetHeight;
    if(span<=0)return null;
    const ratio=(delta:number)=>Math.max(.12,Math.min(.88,node.ratio+delta/span));
    container.style.setProperty('--split-ratio',String(node.ratio));
    return {
      preview:delta=>container.style.setProperty('--split-ratio',String(ratio(delta))),
      finish:delta=>{
        container.style.removeProperty('--split-ratio');
        if(delta!==null&&ratio(delta)!==node.ratio)adjust(ratio(delta));
      }
    };
  });
  const resizeKey=(event: ReactKeyboardEvent<HTMLDivElement>)=>{
    const positive=horizontal?'ArrowRight':'ArrowDown';
    const negative=horizontal?'ArrowLeft':'ArrowUp';
    if(event.key===positive || event.key===negative){
      event.preventDefault();
      adjust(node.ratio+(event.key===positive?1:-1)*(event.shiftKey?.04:.015));
    }else if(event.key==='Home'||event.key==='End'){
      event.preventDefault();adjust(event.key==='Home'?.12:.88);
    }
  };
  return <div className={'nested-split '+(horizontal?'nested-horizontal':'nested-vertical')}>
    <div className="nested-child" style={{flex:node.ratio+' 1 0%'}}>
      <DockBranch node={node.first} {...shared}/>
    </div>
    <div role="separator" aria-label={'Resize '+node.id} aria-orientation={horizontal?'vertical':'horizontal'}
      className="nested-divider" tabIndex={0} aria-valuemin={12} aria-valuemax={88}
      aria-valuenow={Math.round(node.ratio*100)} onKeyDown={resizeKey} onPointerDown={resize}/>
    <div className="nested-child" style={{flex:(1-node.ratio)+' 1 0%'}}>
      <DockBranch node={node.second} {...shared}/>
    </div>
  </div>;
}
function DockBranch(props: BranchProperties) {
  return props.node.kind==='stack' ? <DockTabs {...props} node={props.node}/>
    : <DockSplitNode {...props} node={props.node}/>;
}
/** Keep the active tab visible in an overflowing tab strip (a panel opened from the palette or Window menu). */
function revealTab(el: HTMLDivElement | null) { el?.scrollIntoView({ block: 'nearest', inline: 'nearest' }); }

export default function NestedDockWorkspace({ tree, setTree, renderPanel, onFloat, onAdopt, onDockBack, onMoved, compact }: Properties) {
  const shelf=useAssetShelf();
  const {bodyRef,preview,beginDrag,startTransfer,transfer}=useDockDrag({
    tree,setTree,onFloat,onAdopt,onMoved,collapsed:shelf?.mode==='closed'
  });
  const stacks=dockStacks(tree);
  const [expanded,setExpanded]=useState<{stack:string;tree:DockTree}|null>(null);
  const maximized=expanded && retainsExpandedStack(expanded.tree.root,tree.root,expanded.stack) ? expanded.stack : null;
  useEffect(()=>{ if(expanded && maximized===null) setExpanded(null); },[expanded,maximized]);
  function toggleMaximize(stack:DockStack,panel:StudioPanel){
    const next=stack.active===panel?tree:activateTab(tree,stack.id,panel);
    if(next!==tree)setTree(next);
    if(nativeConnected()&&stacks.length===1){nativeWindowAction('studio.windowZoom');return;}
    if(maximized===stack.id){setExpanded(null);return;}
    setExpanded({stack:stack.id,tree:next});
  }
  return <div className="nested-workspace-root" {...transfer}>
    {!compact && <div className="nested-toolbar">
        <details className="nested-panels-list">
          <summary>Panels</summary>
          <div className="nested-panels-popover">
            {availableStudioPanels().map(panel=><label key={panel}>
              <input type="checkbox" checked={panelStack(tree,panel)!==null}
                onChange={event=>setTree(t=>event.target.checked
                  ?reopenTab(t,panel,STUDIO_PANEL_HOME[panel]):closeTab(t,panel))}/>
              {STUDIO_PANEL_TITLES[panel]}
            </label>)}
          </div>
        </details>
        <button onClick={()=>setTree(defaultDockTree())}>Reset layout</button>
        <span>Drag tabs to rearrange or out of the window to float them; ⋮ for dock actions</span>
    </div>}
    <div className="nested-workspace-body" ref={bodyRef}>
      <DockBranch node={tree.root} tree={tree} setTree={setTree} renderPanel={renderPanel} onFloat={onFloat}
        onDockBack={onDockBack} maximized={maximized} toggleMaximize={toggleMaximize}
        dragging={preview?.panel??null} stacks={stacks} beginDrag={beginDrag} startTransfer={startTransfer}/>
      {preview&&<DockPreview preview={preview}/>}
    </div>
  </div>;
}
