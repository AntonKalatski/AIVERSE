import type {GraphView,Port} from './graphFramework';
import type {Point,Positioned} from './graphSelection';

export interface PortRef {node:string;port:string}
export interface PortGeometry extends PortRef,Point {type:string;direction:'input'|'output'}
export interface WireGeometry {id:string;from:string;to:string;x1:number;y1:number;x2:number;y2:number}
export const nodeWidth=130;
export const portY=(index:number)=>25+index*14;
export const nodeHeight=(inputs:readonly Port[],outputs:readonly Port[])=>Math.max(54,38+Math.max(inputs.length,outputs.length)*14);
export function graphGeometry(view:GraphView,preview:readonly Positioned[]=[],compact=false){
 const moved=new Map(preview.map(p=>[p.id,p]));
 const nodes=view.nodes.map(n=>({...n,...moved.get(n.id),thumbnail:compact?undefined:n.thumbnail,height:Math.max(nodeHeight(n.inputs,n.outputs),n.values?.length?73:0)+(!compact&&n.thumbnail?72:0)+(n.outputChannels?.length?20:0)}));
 const byId=new Map(nodes.map(n=>[n.id,n]));
 const ports:PortGeometry[]=[];
 const portsByNode=new Map<string,PortGeometry[]>();
 for(const n of nodes){
  const first=ports.length;
  n.inputs.forEach((p,i)=>ports.push({node:n.id,port:p.id,type:p.type,direction:'input',x:n.x,y:n.y+portY(i)}));
  n.outputs.forEach((p,i)=>ports.push({node:n.id,port:p.id,type:p.type,direction:'output',x:n.x+nodeWidth,y:n.y+portY(i)}));
  portsByNode.set(n.id,ports.slice(first));
 }
 const wires:WireGeometry[]=[];
 for(const e of view.links){
  const from=byId.get(e.from),to=byId.get(e.to);
  if(!from||!to)continue;
  const output=from.outputs.findIndex(p=>p.id===e.output),input=to.inputs.findIndex(p=>p.id===e.input);
  if(output<0||input<0)continue;
  wires.push({id:e.id,from:e.from,to:e.to,x1:from.x+nodeWidth,y1:from.y+portY(output),x2:to.x,y2:to.y+portY(input)});
 }
 return {nodes,ports,portsByNode,wires};
}
export function samePort(a:PortRef|null|undefined,b:PortRef):boolean {
 return !!a&&a.node===b.node&&a.port===b.port;
}

// Directed reachability in both directions. Never follow a sibling input
// downstream from a shared parent. A state's back edge is visited only once.
export function graphBranch(links:readonly Pick<WireGeometry,'from'|'to'|'id'>[],selection:readonly string[]) {
 const nodes=new Set(selection),wires=new Set<string>();
 for(const reverse of [false,true]){
  const adjacency=new Map<string,Array<{node:string;wire:string}>>();
  for(const link of links){
   const source=reverse?link.to:link.from;
   const targets=adjacency.get(source)??[];
   targets.push({node:reverse?link.from:link.to,wire:link.id});
   adjacency.set(source,targets);
  }
  const queue=new Set(selection);
  for(const current of queue){
   for(const {node,wire} of adjacency.get(current)??[]){
    wires.add(wire);nodes.add(node);queue.add(node);
   }
  }
 }
 return {nodes,wires};
}
