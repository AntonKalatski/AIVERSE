/** Persistable nested docking geometry; no React, renderer or genre dependencies. */
export const STUDIO_PANELS = ['hierarchy','assets','scene','game','materials','texture_graph','animation','facial_rig','inspector','console','lighting','shader_graph','project','runtime','nereid_flow','rules','build','wind','history','markup_history','terrain','water','roads','tiles','fog','generate','postfx','effects','lightbake','models','scripts','input','overlays','branding','asset_audit','agent','fields','physis','actor','raid','balance','haptics','lockstep','online','liqua','playtest','mods','fx_graph','fx_library','fx_functions','modeling','anim_assets','anim_graph','anim_rig','model_anim','project_import','stats','snapshot_diff','frame_capture','texture_resources','extensions','attachments','terraweave_generator','building_generator','catalog','feature_readiness','caverns','world_persistence','static_geometry','world_explorer','simulation_profiler','project_data','plugin_manager','ai_graph','motion_director','compute_profiler','localization','time_travel','sound_generator','device_telemetry','collab','neural_models','video_mocap','video','voice_chat','splats','speech','pulse_profiler'] as const;
export type BuiltinStudioPanel = typeof STUDIO_PANELS[number];
/** Window of an installed plugin: `plugin:<plugin id>/<window id>`. Registered at runtime from the native host. */
export type PluginPanel = `plugin:${string}`;
export type StudioPanel = BuiltinStudioPanel | PluginPanel;
const PLUGIN_PANEL = /^plugin:[a-z0-9][a-z0-9-]{1,62}\/[a-z0-9][a-z0-9_-]{0,31}$/;
/** Human Creator moved to the catalog plugin `human-creator` (AIVERSE-SDK-HumanCreator) in 4.1.0. Saved layouts and
 *  workspaces that named the old built-in windows open the plugin's windows in their place. */
export const HUMAN_CREATOR_PANELS = {human_creator:'plugin:human-creator/creator', human_appearance:'plugin:human-creator/appearance'} as const;
const movedPanel=(tab: unknown)=>typeof tab==='string' && tab in HUMAN_CREATOR_PANELS ? HUMAN_CREATOR_PANELS[tab as keyof typeof HUMAN_CREATOR_PANELS] : tab;
export function isPluginPanel(value: unknown): value is PluginPanel {
  return typeof value === 'string' && PLUGIN_PANEL.test(value);
}
/** Installed plugin windows, in Window menu order. Titles live in STUDIO_PANEL_TITLES like built-in panels. */
let pluginPanelList: PluginPanel[] = [];
export function pluginPanels(): readonly PluginPanel[] { return pluginPanelList; }
export function registerPluginPanels(windows: ReadonlyArray<{ panel: string; title: string }>): void {
  pluginPanelList = [];
  for (const w of windows) {
    if (!isPluginPanel(w.panel)) continue;
    pluginPanelList.push(w.panel);
    STUDIO_PANEL_TITLES[w.panel] = w.title;
    STUDIO_PANEL_HOME[w.panel] = 'dock-center';
  }
}
/** Title of a plugin window that is not available now (plugin off or removed), so its tab keeps its name. */
export function rememberPluginPanelTitle(panel: string, title: string): void {
  if (isPluginPanel(panel) && title && !(panel in STUDIO_PANEL_TITLES)) STUDIO_PANEL_TITLES[panel] = title;
}
/** Every panel this window can show: built-in panels and installed plugin windows. */
export function isStudioPanel(value: unknown): value is StudioPanel {
  return typeof value === 'string' && ((STUDIO_PANELS as readonly string[]).includes(value) || isPluginPanel(value));
}
/** Built-in panels whose native operations depend on a build option (Motion Director: AIVERSE_MOTION_DIRECTOR).
 *  They stay registered (saved layouts keep working) but menus, the palette and the panel inventory list them only
 *  after the host reported their operations through studio.ops. */
const GATED_PANELS = new Map<BuiltinStudioPanel, boolean>([['motion_director', false], ['video_mocap', false]]);
export function panelAvailable(panel: StudioPanel): boolean { return GATED_PANELS.get(panel as BuiltinStudioPanel) ?? true; }
export function setPanelAvailable(panel: BuiltinStudioPanel, available: boolean): void { if (GATED_PANELS.has(panel)) GATED_PANELS.set(panel, available); }
export function gatedPanels(): BuiltinStudioPanel[] { return [...GATED_PANELS.keys()]; }
/** STUDIO_PANELS without gated panels the current host does not provide. */
export function availableStudioPanels(): BuiltinStudioPanel[] { return STUDIO_PANELS.filter(panelAvailable); }
/** Single metadata source for the UI shell and AI-authored panel integrations. */
const BUILTIN_TITLES: Record<StudioPanel,string> = {
  hierarchy: 'Hierarchy', assets: 'Assets', scene: 'Scene', game: 'Game',
  materials: 'Materials', texture_graph: 'Texture Graph', animation: 'Animation', facial_rig: 'Facial Rig', inspector: 'Inspector', console: 'Console', lighting: 'Lighting', shader_graph: 'Shader Graph', project: 'Project',
  runtime: "Runtime",
  nereid_flow: "NEREID Water",
  rules: "Rules",
  build: "Build",
  wind: "Wind",
  history: "History",
  markup_history: "MARKUP History",
  terrain: "Terrain",
  water: "Water",
  roads: "Roads",
  tiles: "Tiles",
  fog: "Fog of War",
  generate: "Generate",
  postfx: "Post FX",
  effects: "Effects",
  lightbake: "Light Bake",
  models: "Models",
  scripts: "Scripts",
  input: "Input",
  overlays: "Overlays",
  branding: "Branding",
  asset_audit: "Asset Audit",
  agent: "Agent",
  stats: "Statistics",
  snapshot_diff: "Snapshot Diff",
  frame_capture: "Frame Capture",
  texture_resources: "Texture Resources",
  extensions: "Extensions",
  attachments: "Attachments",
  fields: "Fields",
  physis: "PHYSIS",
  actor: "Actors & Cameras",
  raid: "Raid",
  balance: "Balance",
  haptics: "Haptics",
  voice_chat: "Voice Chat",
  lockstep: "Lockstep",
  online: "Online backend",
  playtest: "Playtest",
  mods: "Player mods",
  liqua: "Liquids",
  fx_graph: "SpectraFX Graph",
  fx_library: "SpectraFX Library",
  fx_functions: "SpectraFX Functions",
  modeling: "Modeling",
  anim_assets: "Animation Assets",
  anim_graph: "Animation Graph",
  anim_rig: "Animation Rig",
  motion_director: "Motion Director",
  video_mocap: "Video mocap",
  model_anim: "Model Animation",
  project_import: "Import Project",
  static_geometry: "Static Geometry",
  world_explorer: "World Explorer",
  simulation_profiler: "Simulation Profiler",
  world_persistence: "World Persistence",
  terraweave_generator: "TerraWeave Generator",
  building_generator: "Building Generator",
  catalog: "Catalog",
  feature_readiness: "Feature Readiness",
  caverns: "Caverns",
  project_data: "Project Data",
  plugin_manager: "Plugin Manager",
  ai_graph: "AI Graph",
  compute_profiler: "Compute Profiler",
  localization: "Localization",
  time_travel: "Time Travel",
  sound_generator: "Sound Generator",
  speech: "Speech",
  device_telemetry: "Device Telemetry",
  collab: "Collaboration",
  neural_models: "Neural Models",
  video: "Video",
  splats: "Scans",
  pulse_profiler: "PULSE"
};
/** A plugin window not registered yet (layout restored before the plugin list arrives) shows its plugin id. */
export const STUDIO_PANEL_TITLES: Record<StudioPanel,string> = new Proxy(BUILTIN_TITLES, {
  get: (titles, key) => typeof key === 'string' && !(key in titles) && isPluginPanel(key)
    ? key.slice('plugin:'.length).split('/')[0] : Reflect.get(titles, key),
});
export const STUDIO_PANEL_HOME: Record<StudioPanel,string> = {
  hierarchy: 'dock-left', assets: 'dock-bottom', scene: 'dock-center', game: 'dock-center',
  materials: 'dock-center', texture_graph: 'dock-center', animation: 'dock-center', facial_rig: 'dock-center', inspector: 'dock-right', console: 'dock-bottom', lighting: 'dock-right', shader_graph: 'dock-center', project: 'dock-left',
  runtime: "dock-right",
  nereid_flow: "dock-right",
  rules: "dock-center",
  build: "dock-center",
  wind: "dock-right",
  history: "dock-right",
  markup_history: "dock-center",
  terrain: "dock-right",
  water: "dock-right",
  roads: "dock-right",
  tiles: "dock-right",
  fog: "dock-right",
  generate: "dock-right",
  postfx: "dock-right",
  effects: "dock-right",
  lightbake: "dock-right",
  models: "dock-right",
  scripts: "dock-center",
  input: "dock-right",
  overlays: "dock-center",
  branding: "dock-right",
  asset_audit: "dock-right",
  agent: "dock-bottom",
  stats: "dock-right",
  snapshot_diff: "dock-center",
  frame_capture: "dock-bottom",
  texture_resources: "dock-bottom",
  extensions: "dock-right",
  attachments: "dock-right",
  fields: "dock-right",
  physis: "dock-right",
  actor: "dock-right",
  raid: "dock-right",
  balance: "dock-right",
  haptics: "dock-right",
  voice_chat: "dock-right",
  lockstep: "dock-right",
  online: "dock-right",
  playtest: "dock-right",
  mods: "dock-right",
  liqua: "dock-right",
  fx_graph: "dock-right",
  fx_library: "dock-right",
  fx_functions: "dock-right",
  modeling: "dock-right",
  anim_assets: "dock-right",
  anim_graph: "dock-center",
  anim_rig: "dock-center",
  motion_director: "dock-center",
  video_mocap: "dock-center",
  model_anim: "dock-right",
  project_import: "dock-right",
  static_geometry: "dock-right",
  world_explorer: "dock-right",
  simulation_profiler: "dock-bottom",
  world_persistence: "dock-right",
  terraweave_generator: "dock-right",
  building_generator: "dock-right",
  catalog: "dock-right",
  feature_readiness: "dock-center",
  caverns: "dock-right",
  project_data: "dock-center",
  plugin_manager: "dock-right",
  ai_graph: "dock-center",
  compute_profiler: "dock-bottom",
  localization: "dock-bottom",
  time_travel: "dock-bottom",
  sound_generator: "dock-right",
  speech: "dock-right",
  device_telemetry: "dock-bottom",
  collab: "dock-right",
  neural_models: "dock-right",
  video: "dock-right",
  splats: "dock-right",
  pulse_profiler: "dock-center"
};

export type DockAxis = 'horizontal' | 'vertical';
export type DockEdge = 'left' | 'right' | 'top' | 'bottom';
export interface DockStack { kind: 'stack'; id: string; tabs: StudioPanel[]; active: StudioPanel | null }
export interface DockSplit { kind: 'split'; id: string; axis: DockAxis; ratio: number; first: DockNode; second: DockNode }
export type DockNode = DockStack | DockSplit;
export interface DockTree { version: 3; root: DockNode }
export interface PreviousDockLayout { areas: Record<string, unknown>; active?: Record<string, unknown>; leftSize?: number; rightSize?: number; bottomSize?: number }
const ALL = new Set<string>(STUDIO_PANELS);
const STORAGE_KEY = 'aiverse.studio.dock.v3';
const PREVIOUS_KEY = 'aiverse.studio.dock.v2';
const MIN_RATIO = .12, MAX_RATIO = .88;
const MAX_DEPTH = 8, MAX_NODES = 48;
// A plugin window stays in a saved layout while the plugin is removed; its tab then explains that.
function known(value: unknown): value is StudioPanel { return typeof value === 'string' && (ALL.has(value) || isPluginPanel(value)); }
function object(value: unknown): Record<string, unknown> | null {
  return value !== null && typeof value === 'object' && !Array.isArray(value) ? value as Record<string, unknown> : null;
}
function size(value: unknown, fallback: number, min: number, max: number): number {
  return typeof value === 'number' && Number.isFinite(value) ? Math.min(max,Math.max(min,value)) : fallback;
}
function stack(id: string, tabs: StudioPanel[], active: StudioPanel | null = tabs[0] ?? null): DockStack {
  return {kind:'stack',id,tabs,active};
}
function split(id: string, axis: DockAxis, ratio: number, first: DockNode, second: DockNode): DockSplit {
  return {kind:'split',id,axis,ratio,first,second};
}
/** On-demand tools include Catalog, TerraWeave Generator, Texture Graph,
 * Project Data, Plugin Manager and AI Graph. Keep them registered and reopenable
 * without adding more default tabs. */
export function defaultDockTree(): DockTree {
  return { version:3, root:split('root','vertical',.76,
    split('split-body-left','horizontal',.19,
      stack('dock-left',['hierarchy','project'],'hierarchy'),
      split('split-body-right','horizontal',.72,
        stack('dock-center',['scene','game','materials','animation','facial_rig','shader_graph','anim_graph','anim_rig','rules','build','scripts','snapshot_diff','feature_readiness','overlays','markup_history'],'scene'),
        stack('dock-right',['inspector','lighting','runtime','nereid_flow','wind','history','terrain','water','roads','tiles','fog','generate','postfx','effects','lightbake','models','input','branding','asset_audit','fields','physis','actor','raid','balance','haptics','lockstep','online','liqua','playtest','mods','fx_graph','fx_library','fx_functions','modeling','anim_assets','model_anim','project_import','stats','extensions','attachments','world_persistence','static_geometry','building_generator','caverns','world_explorer'],'inspector'))),
    stack('dock-bottom',['assets','console','agent','frame_capture','texture_resources','simulation_profiler'],'assets')) };
}
function traverse(node: DockNode, visitor: (n: DockNode)=>void): void {
  visitor(node);
  if(node.kind==='split') { traverse(node.first,visitor); traverse(node.second,visitor); }
}
/** Collapse empty source docks so the adjacent panel immediately fills the space.
 * Preserve one empty center stack when all windows are closed.
 */
function compactDockNode(node: DockNode): DockNode | null {
  if(node.kind==='stack')return node.tabs.length>0?node:null;
  const a=compactDockNode(node.first),b=compactDockNode(node.second);
  if(!a)return b;
  if(!b)return a;
  return {...node,first:a,second:b};
}
function compactDockTree(tree: DockTree): DockTree {
  return {version:3,root:compactDockNode(tree.root)??stack('dock-center',[],null)};
}
export function dockStacks(tree: DockTree): DockStack[] {
  const results: DockStack[]=[];
  traverse(tree.root,node=>{ if(node.kind==='stack')results.push(node); });
  return results;
}
export function findDockStack(tree: DockTree, id: string): DockStack | null {
  return dockStacks(tree).find(s=>s.id===id) ?? null;
}
export function panelStack(tree: DockTree, panel: StudioPanel): string | null {
  return dockStacks(tree).find(s=>s.tabs.includes(panel))?.id ?? null;
}
export function normalizeDockTree(input: unknown): DockTree {
  const source=object(input);
  if(!source || !object(source.root))return defaultDockTree();
  let count=0;
  const seenIds=new Set<string>(), seenPanels=new Set<StudioPanel>();
  function visit(inputNode: unknown, depth: number): DockNode | null {
    const value=object(inputNode);
    if(!value || depth>MAX_DEPTH || ++count>MAX_NODES) return null;
    const rawId=typeof value.id==='string' && /^[a-z0-9_-]{1,60}$/i.test(value.id) ? value.id : "node-"+count;
    const id=seenIds.has(rawId)?"node-"+count+"-"+depth:rawId;
    seenIds.add(id);
    if(value.kind==='stack') {
      const tabs: StudioPanel[]=[];
      if(Array.isArray(value.tabs))for(const raw of value.tabs) {
        const tab=movedPanel(raw);
        if(known(tab) && !seenPanels.has(tab)) { tabs.push(tab);seenPanels.add(tab); }
      }
      const active=movedPanel(value.active);
      return stack(id,tabs,known(active) && tabs.includes(active) ? active : tabs[0] ?? null);
    }
    if(value.kind==='split') {
      const axis: DockAxis=value.axis==='vertical'?'vertical':'horizontal';
      const first=visit(value.first,depth+1),second=visit(value.second,depth+1);
      if(!first || !second)return null;
      return split(id,axis,size(value.ratio,.5,MIN_RATIO,MAX_RATIO),first,second);
    }
    return null;
  }
  const root=visit(source.root,0);
  return root ? compactDockTree({version:3,root}) : defaultDockTree();
}
function update(node: DockNode, id: string, change: (node: DockNode)=>DockNode): DockNode {
  if(node.id===id)return change(node);
  return node.kind==='split'?{...node,first:update(node.first,id,change),second:update(node.second,id,change)}:node;
}
function remove(node: DockNode, panel: StudioPanel): DockNode {
  if(node.kind==='split')return {...node,first:remove(node.first,panel),second:remove(node.second,panel)};
  if(!node.tabs.includes(panel))return node;
  const tabs=node.tabs.filter(x=>x!==panel);
  return {...node,tabs,active:node.active===panel?tabs[0]??null:node.active};
}
function newId(tree: DockTree, prefix: string): string {
  const ids=new Set<string>();traverse(tree.root,n=>ids.add(n.id));
  for(let i=1;i<=MAX_NODES+1;i++)if(!ids.has(prefix+"-"+i))return prefix+"-"+i;
  return prefix+"-"+(MAX_NODES+2);
}
export function moveTab(tree: DockTree, panel: StudioPanel, stackId: string, before?: StudioPanel): DockTree {
  const t=normalizeDockTree(tree);
  if(!known(panel) || !findDockStack(t,stackId))return t;
  if(before===panel&&panelStack(t,panel)===stackId)return tree;
  const without=remove(t.root,panel);
  const root=update(without,stackId,n=>{
    if(n.kind!=='stack')return n;
    const tabs=[...n.tabs];
    const at=before?tabs.indexOf(before):-1;
    if(at<0)tabs.push(panel);else tabs.splice(at,0,panel);
    return {...n,tabs,active:panel};
  });
  return compactDockTree({version:3,root});
}
export function closeTab(tree: DockTree, panel: StudioPanel): DockTree {
  const t=normalizeDockTree(tree);
  return compactDockTree({version:3,root:remove(t.root,panel)});
}
/** Switching tabs within the expanded stack keeps the same workspace geometry. */
export function retainsExpandedStack(before: DockNode, after: DockNode, stackId: string): boolean {
  if (before === after) return true;
  if (before.id !== after.id) return false;
  if (before.kind === 'split' && after.kind === 'split')
    return before.axis === after.axis && before.ratio === after.ratio &&
      retainsExpandedStack(before.first, after.first, stackId) && retainsExpandedStack(before.second, after.second, stackId);
  return before.kind === 'stack' && after.kind === 'stack' &&
    (before.id === stackId || before.active === after.active) &&
    before.tabs.length === after.tabs.length && before.tabs.every((panel, index) => panel === after.tabs[index]);
}

export function activateTab(tree: DockTree, stackId: string, panel: StudioPanel): DockTree {
  const t=normalizeDockTree(tree);
  return {version:3,root:update(t.root,stackId,n=>n.kind==='stack' && n.tabs.includes(panel)?{...n,active:panel}:n)};
}
/** Reconstruct preferred regions pruned when their last tab moved away. */
export function reopenTab(tree: DockTree, panel: StudioPanel, preferredStackId=STUDIO_PANEL_HOME[panel]): DockTree {
  const t=normalizeDockTree(tree);
  if(!known(panel))return t;
  const present=panelStack(t,panel);
  if(present)return activateTab(t,present,panel);
  const existing=findDockStack(t,preferredStackId);
  if(existing)return moveTab(t,panel,existing.id);

  const panes=dockStacks(t);
  const anchor=findDockStack(t,'dock-center')??panes[0];
  if(!anchor)return defaultDockTree();
  if(panes.length>=24)return moveTab(t,panel,anchor.id);
  const fresh=stack(preferredStackId,[panel],panel);
  const splitId=newId(t,'split');
  if(preferredStackId==='dock-bottom')
    return normalizeDockTree({version:3,root:split(splitId,'vertical',.76,t.root,fresh)});
  const early=preferredStackId==='dock-left';
  const ratio=early?.19:.72;
  return normalizeDockTree({version:3,root:update(t.root,anchor.id,n=>
    split(splitId,'horizontal',ratio,early?fresh:n,early?n:fresh))});
}
export function resizeDockSplit(tree: DockTree, id: string, ratio: number): DockTree {
  const t=normalizeDockTree(tree);
  if(!Number.isFinite(ratio))return t;
  return {version:3,root:update(t.root,id,n=>n.kind==='split'?{...n,ratio:size(ratio,.5,MIN_RATIO,MAX_RATIO)}:n)};
}
// Invalid serialized input falls back to the default workspace. An interactive
// split must instead leave the user's current layout intact at the depth limit.
function checkedSplit(original:DockTree,root:DockNode):DockTree{
  const compact=compactDockTree({version:3,root});
  const fits=(node:DockNode,depth:number):boolean=>depth<=MAX_DEPTH&&
    (node.kind==='stack'||(fits(node.first,depth+1)&&fits(node.second,depth+1)));
  return fits(compact.root,0)&&dockStacks(compact).length<=24?compact:original;
}
/** Dock a panel against the whole workspace, so a bottom strip can become a full-height column. */
export function splitDockRoot(tree: DockTree, panel: StudioPanel, side: DockEdge): DockTree {
  const t=normalizeDockTree(tree);
  if(!known(panel))return tree;
  if(t.root.kind==='stack'&&(t.root.tabs.length===0||(t.root.tabs.length===1&&t.root.tabs[0]===panel)))return tree;
  const splitId=newId(t,'split'), stackIdNew=newId(t,'dock');
  const next=compactDockTree({version:3,root:remove(t.root,panel)});
  const axis:DockAxis=side==='left'||side==='right'?'horizontal':'vertical';
  const early=side==='left'||side==='top';
  const portion=axis==='horizontal'?.22:.28;
  const fresh=stack(stackIdNew,[panel],panel);
  return checkedSplit(tree,split(splitId,axis,early?portion:1-portion,early?fresh:next.root,early?next.root:fresh));
}
export function splitDockStack(tree: DockTree, panel: StudioPanel, stackId: string, side: DockEdge): DockTree {
  const t=normalizeDockTree(tree),target=findDockStack(t,stackId);
  if(!target || !known(panel))return t;
  const from=panelStack(t,panel);
  if(from===stackId && target.tabs.length===1)return tree;
  const next=remove(t.root,panel);
  const splitId=newId(t,'split'), stackIdNew=newId(t,'dock');
  const axis:DockAxis=side==='left'||side==='right'?'horizontal':'vertical';
  const early=side==='left'||side==='top';
  const root=update(next,stackId,n=>{
    if(n.kind!=='stack')return n;
    const fresh=stack(stackIdNew,[panel],panel);
    return split(splitId,axis,.5,early?fresh:n,early?n:fresh);
  });
  return checkedSplit(tree,root);
}
export function migrateDockV2(input: unknown): DockTree {
  const v=object(input),areas=object(v?.areas),active=object(v?.active);
  if(!areas)return defaultDockTree();
  const baseline=defaultDockTree();
  const byArea:Record<string,string>={left:'dock-left',center:'dock-center',right:'dock-right',bottom:'dock-bottom'};
  let root=baseline.root;
  const taken=new Set<StudioPanel>();
  for(const [area,stackId] of Object.entries(byArea)) {
    const raw=areas[area]; const tabs:StudioPanel[]=[];
    if(Array.isArray(raw))for(const x of raw)if(known(x)&&!taken.has(x)) {tabs.push(x);taken.add(x);}
    root=update(root,stackId,n=>n.kind==='stack'?{...n,tabs,active:known(active?.[area]) && tabs.includes(active[area] as StudioPanel)?active[area] as StudioPanel:tabs[0]??null}:n);
  }
  const left=size(v?.leftSize,260,180,600),right=size(v?.rightSize,300,180,600),bottom=size(v?.bottomSize,180,110,480);
  const top=update(root,'root',n=>n.kind==='split'?{...n,ratio:.12+(.88-.12)*Math.max(0,1-bottom/800)}:n);
  const withLeft=update(top,'split-body-left',n=>n.kind==='split'?{...n,ratio:size(left/1200,.21,.12,.88)}:n);
  const withRight=update(withLeft,'split-body-right',n=>n.kind==='split'?{...n,ratio:size(1-right/1000,.77,.12,.88)}:n);
  return normalizeDockTree({version:3,root:withRight});
}
export const DOCK_PRESET_EVENT='aiverse:dock-preset';
export function characterDockTree(): DockTree {
  return {version:3, root:split('root','horizontal',.15,
    stack('dock-left',['hierarchy','project'],'hierarchy'),
    split('split-body-right','horizontal',.78,
      stack('dock-center',[HUMAN_CREATOR_PANELS.human_creator,HUMAN_CREATOR_PANELS.human_appearance,'facial_rig','scene'],HUMAN_CREATOR_PANELS.human_creator),
      stack('dock-right',['inspector','lighting'],'inspector')))};
}
export function readNestedDock(): DockTree {
  if(typeof window==='undefined')return defaultDockTree();
  try{
    const stored=window.localStorage.getItem(STORAGE_KEY);
    if(stored!==null)return normalizeDockTree(JSON.parse(stored) as unknown);
    const previous=window.localStorage.getItem(PREVIOUS_KEY);
    return previous!==null?migrateDockV2(JSON.parse(previous) as unknown):defaultDockTree();
  }catch{return defaultDockTree();}
}
export function saveNestedDock(tree: DockTree): void {
  if(typeof window==='undefined')return;
  try{window.localStorage.setItem(STORAGE_KEY,JSON.stringify(normalizeDockTree(tree)));}catch{}
}
// Tabs of the Human Creator plugin keep their names before the plugin is installed (Character workspace, old layouts).
rememberPluginPanelTitle(HUMAN_CREATOR_PANELS.human_creator, 'Character Creator');
rememberPluginPanelTitle(HUMAN_CREATOR_PANELS.human_appearance, 'VIVID Appearance');
