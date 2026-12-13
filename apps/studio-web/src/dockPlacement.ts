import {findDockStack,moveTab,panelStack,splitDockRoot,splitDockStack} from './nestedDock.ts';
import type {DockEdge,DockNode,DockTree,StudioPanel} from './nestedDock.ts';

export interface Box {left:number;top:number;width:number;height:number}
export interface DockArea extends Box {
  id:string;
  barBottom:number;
  stripLeft:number;
  stripRight:number;
  tabs:{panel:StudioPanel;left:number;right:number}[];
}
export type Placement =
  | {kind:'insert';stack:string;before?:StudioPanel;marker:Box}
  | {kind:'merge';stack:string}
  | {kind:'split';stack:string;edge:DockEdge}
  | {kind:'workspace';edge:DockEdge};

const contains=(b:Box,x:number,y:number)=>x>=b.left&&y>=b.top&&x<b.left+b.width&&y<b.top+b.height;
const clamp=(v:number,min:number,max:number)=>Math.max(min,Math.min(max,v));

/** Full-window splits have explicit, small handles. They never cover the middle of a tab. */
export function windowHandles(b:Box):Record<DockEdge,Box>{
  const left=b.left+(b.width-72)/2,top=b.top+(b.height-72)/2;
  return {
    left:{left:b.left,top,width:14,height:72},
    right:{left:b.left+b.width-14,top,width:14,height:72},
    top:{left,top:b.top,width:72,height:9},
    bottom:{left,top:b.top+b.height-9,width:72,height:9}
  };
}

export function dockTarget(body:Box,areas:DockArea[],x:number,y:number):Placement|null {
  if(!contains(body,x,y))return null;
  const handles=windowHandles(body);
  for(const edge of Object.keys(handles) as DockEdge[]){
    if(contains(handles[edge],x,y))return {kind:'workspace',edge};
  }
  const area=areas.find(a=>contains(a,x,y));
  if(!area)return null;
  const stack=area.id;
  // Include the whole collapsed drawer and blank space after the last tab.
  if(y<area.barBottom||area.height<40){
    const px=clamp(x,area.stripLeft,area.stripRight);
    const before=area.tabs.find(t=>px<(t.left+t.right)/2);
    const line=before?.left??area.tabs.at(-1)?.right??area.stripLeft;
    return {kind:'insert',stack,before:before?.panel,marker:{
      left:clamp(line,area.stripLeft+2,area.stripRight-2)-1.5,top:area.top+3,
      width:3,height:Math.max(4,area.barBottom-area.top-6)}};
  }
  // Prefer a tab in the large central area. Nearest edge wins in a corner.
  const width=area.width,height=area.top+area.height-area.barBottom;
  const sides:[DockEdge,number][]=[];
  if(width>=246)sides.push(['left',x-area.left],['right',area.left+width-x]);
  if(height>=164)sides.push(['top',y-area.barBottom],['bottom',area.top+area.height-y]);
  const nearest=sides.sort((a,b)=>a[1]-b[1])[0];
  const band=clamp(Math.min(width,height)*.19,24,84);
  if(nearest&&nearest[1]<band)return {kind:'split',stack,edge:nearest[0]};
  return {kind:'merge',stack};
}

/** Preview and commit use the same operation, including pruning the last tab of a source stack. */
export function placePanel(tree:DockTree,panel:StudioPanel,target:Placement):DockTree{
  if(target.kind==='workspace')return splitDockRoot(tree,panel,target.edge);
  if(target.kind==='split')return splitDockStack(tree,panel,target.stack,target.edge);
  const stack=findDockStack(tree,target.stack);
  if(!stack)return tree;
  const index=stack.tabs.indexOf(panel);
  const before=target.kind==='insert'?target.before:undefined;
  if(index>=0&&(target.kind==='merge'||before===panel||before===stack.tabs[index+1]))return tree;
  return moveTab(tree,panel,target.stack,before);
}

/** Mirror the flex splits, including a collapsed asset shelf. Rects are in workspace coordinates. */
export function panelBounds(tree:DockTree,panel:StudioPanel,body:Box,collapsed:boolean):Box|null{
  const id=panelStack(tree,panel);
  function visit(node:DockNode,box:Box):Box|null{
    if(node.kind==='stack')return node.id===id?box:null;
    const horizontal=node.axis==='horizontal';
    const shelf=collapsed&&node===tree.root&&!horizontal&&node.second.kind==='stack'&&
      node.second.id==='dock-bottom'&&node.second.active==='assets';
    const extent=horizontal?box.width:box.height;
    const gap=shelf?0:6;
    const first=shelf?Math.max(0,extent-31):Math.max(0,extent-gap)*node.ratio;
    const second=Math.max(0,extent-first-gap);
    return visit(node.first,horizontal?{...box,width:first}:{...box,height:first})??
      visit(node.second,horizontal?{...box,left:box.left+first+gap,width:second}
        :{...box,top:box.top+first+gap,height:second});
  }
  return visit(tree.root,body);
}
