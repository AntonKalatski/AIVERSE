import { useLuaMenu } from './useLuaMenu';
import RoadsPanel from './RoadsPanel';
import AnimationAssetsPanel from './AnimationAssetsPanel';
import DifficultyPanel from './DifficultyPanel';
import BrandingPanel from './BrandingPanel';
import type { StudioScriptMessage } from '../types';
// AI-friendly rendering surface: keep App.tsx as the application shell.
// For a new editor panel, register a typed panel ID in nestedDock.ts,
// then insert one render case below. All data mutations still use Studio Bridge.
import { useEffect, useRef, useState, type ReactNode, type MouseEvent } from 'react';
import { StudioButton } from '../ui';
import GameMarkup from './GameMarkup';
import type { StudioMarkupScope } from '../types';
import {
  Activity,
  Focus, RotateCcw, MoreHorizontal
} from 'lucide-react';
import type { StudioEntity, StudioInspector, StudioSnapshot } from '../types';
import { invoke } from '../bridge';
import { isPluginPanel, type StudioPanel } from '../nestedDock';
import ViewportPlaceholder from '../components/ViewportPlaceholder';
import MovementRoadTool from '../components/MovementRoadTool';
import SceneToolbar from '../components/SceneToolbar';
import { ExtensionSlot, StudioPart } from '../components/ExtensionSlot';
import RulesPanel from './RulesPanel';
import AssetsPanel from '../components/AssetsPanel';
import LightingPanel from './LightingPanel';
import LightBakePanel from './LightBakePanel';
import MaterialsPanel from './MaterialsPanel';
import ShaderGraphPanel from './ShaderGraphPanel';
import AiGraphPanel from './AiGraphPanel';
import AnimationGraphPanel from './AnimationGraphPanel';
import FacialRigPanel from './FacialRigPanel';
import { studioSceneMode } from './sceneState';
import HierarchyPanel from './HierarchyPanel';
import InspectorPanel from './InspectorPanel';
import GamePanel from './GamePanel';

import ProjectPanel from './generated/ProjectPanel';

import RuntimePanel from './generated/RuntimePanel';
import BuildPanel from './BuildPanel';
import ConsolePanel from './ConsolePanel';
import StaticGeometryPanel from './StaticGeometryPanel';
import LensCameraPanel from './LensCameraPanel';
import ToolPanel from './ToolPanel';
import OverlayPlacement from './OverlayPlacement';
import SpectraDataInterfacesPanel from './SpectraDataInterfacesPanel';
import SpectraLibraryPanel from './SpectraLibraryPanel';
import SpectraGpuFiles from './SpectraGpuFiles';
import EffectsPanel from './EffectsPanel';
import ProjectImportPanel from './ProjectImportPanel';
import AgentPanel from './AgentPanel';
import AnimationTimeline from './AnimationTimeline';
import MotionDirectorPanel from './MotionDirectorPanel';
import VideoMocapPanel from './VideoMocapPanel';
import PostFxPanel from './PostFxPanel';
import ProjectHub from '../components/ProjectHub';
import ExtensionsPanel from './ExtensionsPanel';
import AttachmentsPanel from './AttachmentsPanel';
import { FrameCapturePanel, SnapshotDiffPanel, StatsPanel, TextureResourcesPanel } from './InsightPanels';
import { AuditPanel, FogPanel, InputPanel, ScriptsPanel } from './ProjectToolPanels';
import HistoryPanel from './HistoryPanel';
import MarkupHistoryPanel from './MarkupHistoryPanel';
import { LiveHierarchy, LiveInspector, PreviewInspector, LiveSwitch } from './LivePanels';
import { useLivePlay } from './livePlay';

import NereidFlowPanel from './generated/NereidFlowPanel';

import WindPanel from './generated/WindPanel';


import WorldPersistencePanel from './WorldPersistencePanel';
import WorldExplorerPanel from './generated/WorldExplorerPanel';
import SimulationProfilerPanel from './generated/SimulationProfilerPanel';
import ComputeProfilerPanel from './generated/ComputeProfilerPanel';
import SoundGeneratorPanel from './SoundGeneratorPanel';
import SpeechPanel from './SpeechPanel';
import NeuralModelsPanel from './NeuralModelsPanel';
import VideoPanel from './VideoPanel';
import SplatPanel from './SplatPanel';
import DeviceTelemetryPanel from './generated/DeviceTelemetryPanel';
import CollabPanel from './generated/CollabPanel';
import LocalizationPanel from './generated/LocalizationPanel';
import TimeTravelPanel from './generated/TimeTravelPanel';
import TerraweaveGeneratorPanel from './generated/TerraweaveGeneratorPanel';
import BuildingGeneratorPanel from './generated/BuildingGeneratorPanel';
import CavernsPanel from './generated/CavernsPanel';

import CatalogPanel from './generated/CatalogPanel';
import FeatureReadinessPanel from './FeatureReadinessPanel';

import ProjectDataPanel from './generated/ProjectDataPanel';
export type InspectorRecord = {kind:"block";key:string;index?:number} | {kind:"player";slot:number} | {kind:"wave"|"trigger";index:number} | {kind:"area"|"region"|"body";key:string};

import PluginManagerPanel from './generated/PluginManagerPanel';
import PluginWindowPanel from './PluginWindowPanel';

import PulseProfilerPanel from './generated/PulseProfilerPanel';

export interface StudioPanelContext {
  snapshot: StudioSnapshot | null;
  busy: boolean;
  setBusy: (value: boolean) => void;
  updateSnapshot: (value: StudioSnapshot) => void;
  connected: boolean;
  openProject: () => Promise<void>;
  search: string;
  setSearch: (value: string) => void;
  rows: Array<{node: StudioEntity; depth: number}>;
  selected: StudioEntity | undefined;
  inspector: StudioInspector | null;
  projectRecord: {group:import("../types").ProjectRuleGroup;key:string}|null;
  inspectorRecord: InspectorRecord|null;
  inspectorPinned: boolean;
  toggleInspectorPin: () => void;
  select: (id: string | null, mode?: 'replace' | 'add' | 'toggle') => Promise<void>;
  selectIds: (ids: string[], mode?: 'replace' | 'add' | 'toggle') => Promise<void>;
  /** Scene object under the cursor (Scene or Hierarchy hover). */
  hoverId: string;
  changeProperty: (key: string, value: string | number | boolean, componentId?: string) => Promise<void>;
  /** Apply a snapshot from an Inspector action without dropping the Inspector pin. */
  commitSnapshot: (value: StudioSnapshot) => void;
  /** A game runs in the Game panel: Hierarchy / Inspector offer the live view. */
  graphRoute:(panel:'anim_graph'|'anim_rig')=>import('./AnimationGraphPanel').GraphOpenRoute;
  natureRoute?:import('../types').NatureOpenRoute;
  animationRoute:import('../types').AnimationAuthoringRoute;
  scriptLocation:{path:string;line:number} | null;
  openScript:(path:string,line:number)=>void;
  consumeScriptLocation:()=>void;
  scriptErrors?: StudioScriptMessage[];
  liveSelection?: import('./livePlay').LiveRef | null;
  onLiveSelection?: (state:import('../types').StudioGameState)=>void;
  playing?: boolean;
  showPanel: (panel: StudioPanel) => void;
  reportError: (message: string) => void;
}

function PlayHierarchy({ ctx }: { ctx: StudioPanelContext }) {
  const { showLive } = useLivePlay();
  return <LiveSwitch>{showLive ? <LiveHierarchy groupings={ctx.snapshot?.scene.groupings} selection={ctx.liveSelection} onSelected={ctx.onLiveSelection} key={ctx.snapshot?.project.path} project={ctx.snapshot?.project.path}/> : <HierarchyPanel {...ctx}/>}</LiveSwitch>;
}
function EditInspector({ctx}:{ctx:StudioPanelContext}) {
  const detail=ctx.snapshot?.previewInspector;
  return detail && !ctx.inspectorPinned ? <PreviewInspector detail={detail}/> : <InspectorPanel {...ctx}/>;
}
function PlayInspector({ ctx }: { ctx: StudioPanelContext }) {
  const { showLive } = useLivePlay();
  return <LiveSwitch>{showLive ? <LiveInspector selection={ctx.liveSelection} key={ctx.snapshot?.project.path} project={ctx.snapshot?.project.path}/> : <EditInspector ctx={ctx}/>}</LiveSwitch>;
}

function ScenePanel({ctx}: {ctx: StudioPanelContext}) {
  const {snapshot,connected,openProject,selected}=ctx;
  const sceneMode=studioSceneMode(connected,snapshot?.project.path);
  const [status,setStatus]=useState('');
  const [markupScope,setMarkupScope]=useState<StudioMarkupScope|null>(null);
  const [markupReady,setMarkupReady]=useState(false),[markupBusy,setMarkupBusy]=useState(false);
  const ownedMarkup=useRef<StudioMarkupScope|null>(null),generation=useRef(0);
  const document=snapshot?.graphDocument;
  const documentKey=JSON.stringify(document??null);
  useEffect(()=>{
    setMarkupScope(null);setMarkupReady(false);setMarkupBusy(false);
    return ()=>{
      ++generation.current;
      const owned=ownedMarkup.current;ownedMarkup.current=null;
      if(owned)void invoke('studio.sceneMarkup',{...owned,action:'close'}).catch(()=>{});
    };
  },[documentKey,connected]);
  const forgetMarkup=(owned:StudioMarkupScope)=>{
    if(ownedMarkup.current!==owned)return;
    ownedMarkup.current=null;setMarkupScope(null);setMarkupReady(false);
  };
  const startMarkup=async()=>{
    if(!connected||!document||markupBusy||ownedMarkup.current)return;
    const g=generation.current;
    const base={expectedProject:document.projectPath,expectedEpoch:document.epoch,document};
    setMarkupBusy(true);setStatus('');
    try{
      const result=await invoke('studio.sceneMarkup',{...base,action:'start'});
      if(!result.active||!result.lease)throw Error(result.error||'Scene MARKUP unavailable');
      const owned={...base,lease:result.lease};
      if(g!==generation.current){void invoke('studio.sceneMarkup',{...owned,action:'close'}).catch(()=>{});return;}
      ownedMarkup.current=owned;setMarkupScope(owned);
    }catch(e){if(g===generation.current)setStatus(String(e));}
    finally{if(g===generation.current)setMarkupBusy(false);}
  };
  const closeMarkup=async()=>{
    const owned=ownedMarkup.current;if(!owned||markupBusy)return;
    setMarkupBusy(true);
    try{const result=await invoke('studio.sceneMarkup',{...owned,action:'close'});
      if(result.active)throw Error('Scene MARKUP remains active');forgetMarkup(owned);
    }catch(e){setStatus(String(e));}finally{setMarkupBusy(false);}
  };
  const lua=useLuaMenu(ctx.commitSnapshot,ctx.showPanel,setStatus,ctx.reportError);
  const openActions=(event:MouseEvent)=>void lua.open(event,'scene','',[
    {id:'focus',label:'Focus selected object',disabled:!selected,onSelect:()=>void invoke('studio.viewportInput',{kind:'focus'}).catch(e=>ctx.reportError(String(e)))},
    {id:'reset',label:'Reset camera',onSelect:()=>void invoke('studio.viewportInput',{kind:'reset'}).catch(e=>ctx.reportError(String(e)))},
  ],'Scene actions');
  return <>
          <div className="viewport-toolbar">
            <div className="viewport-tools">
              <SceneToolbar documentScope={snapshot?.graphDocument} enabled={connected && sceneMode !== 'welcome' && !markupScope && !markupBusy} projectPath={snapshot?.project.path ?? ''}/>
              {connected && !markupScope && !markupBusy && sceneMode !== 'welcome' && snapshot?.scene.mapRegions && snapshot.graphDocument &&
                <MovementRoadTool key={snapshot.graphDocument.epoch+snapshot.graphDocument.mapPath} scope={snapshot.graphDocument}/>}
              <span className="toolbar-divider"/>
              <button type="button" className="viewport-control" title="Focus selected object (F)"
                aria-label="Focus selected Scene object" disabled={!connected || !selected || !!markupScope || markupBusy}
                onClick={()=>void invoke('studio.viewportInput',{kind:'focus'}).catch(console.warn)}>
                <Focus size={15}/></button>
              <button type="button" className="viewport-control" title="Reset Scene camera (Home)"
                aria-label="Reset Scene camera" disabled={!connected || !!markupScope || markupBusy}
                onClick={()=>void invoke('studio.viewportInput',{kind:'reset'}).catch(console.warn)}>
                <RotateCcw size={15}/></button>
              {connected && !markupScope && !markupBusy && sceneMode !== 'welcome' && <button type="button" className="viewport-control" aria-label="Scene actions" title="Scene actions (Shift + right click)" onClick={openActions}><MoreHorizontal size={15}/></button>}
              {sceneMode !== 'welcome' && <ExtensionSlot slot="scene.toolbar" props={{projectPath: snapshot?.project.path ?? '', selectedId: snapshot?.selectedId ?? null}}/>}
            </div>
            {sceneMode!=='welcome'&&<StudioButton size="sm" disabled={!connected||!document||markupBusy} variant={markupScope?'primary':'secondary'} onClick={()=>void (markupScope?closeMarkup():startMarkup())}>{markupScope?'Close MARKUP':markupBusy?'Capturing…':'MARKUP'}</StudioButton>}
            <span className="render-badge"><Activity size={13}/>
              {sceneMode === 'welcome' ? 'Open project to render' : 'Native Renderer3D (experimental)'}
            </span>
          </div>
          {lua.popup}
          {status && <div role="status">{status}</div>}
          {sceneMode === 'welcome' ?
            <ProjectHub onOpened={(next, openAgent, warning) => { ctx.commitSnapshot(next); if (openAgent) ctx.showPanel('agent'); if (warning) ctx.reportError(warning); }} openOther={() => void openProject()}/> :
            <ViewportPlaceholder title="Scene viewport" active onSceneMenu={openActions} markupActive={!!markupScope||markupBusy} markupReady={markupReady} markup={markupScope&&<GameMarkup key={markupScope.lease} surface="scene" scope={markupScope} onReady={setMarkupReady} onClosed={()=>forgetMarkup(markupScope)} onError={setStatus} onClose={()=>void closeMarkup()}/>}/>}
        </>;
}

export function renderStudioPanel(panel: StudioPanel, ctx: StudioPanelContext): ReactNode {
  if (isPluginPanel(panel)) return <PluginWindowPanel key={panel} panel={panel} projectPath={ctx.snapshot?.project.path ?? ''}/>;
  // Plugins may wrap, replace or hide whole built-in windows (`window.<kind>`; Plugin Manager is protected).
  return <StudioPart part={'window.'+panel} props={{panel, projectPath: ctx.snapshot?.project.path ?? ''}}>{renderBuiltinPanel(panel, ctx)}</StudioPart>;
}

function renderBuiltinPanel(panel: StudioPanel, ctx: StudioPanelContext): ReactNode {
  const {snapshot,select,connected}=ctx;
    switch (panel) {
      case 'hierarchy':
        return ctx.playing ? <PlayHierarchy ctx={ctx}/> : <HierarchyPanel {...ctx}/>;
      case 'assets':
        return <AssetsPanel projectPath={snapshot?.project.path ?? ''}/>;
      case 'inspector':
        return ctx.playing ? <PlayInspector ctx={ctx}/> : <EditInspector ctx={ctx}/>;
      case 'ai_graph': return <AiGraphPanel key={JSON.stringify([snapshot?.project.path,snapshot?.graphDocument?.epoch])} project={snapshot?.project.path??''} epoch={snapshot?.graphDocument?.epoch} assetHistoryVersion={snapshot?.project.assetHistoryVersion} playing={!!ctx.playing} liveSelection={ctx.liveSelection} onSaved={()=>void invoke('studio.snapshot',{}).then(ctx.commitSnapshot).catch(()=>{})}/>;
      case 'postfx': return <PostFxPanel snapshot={snapshot} commitSnapshot={ctx.commitSnapshot}/>;
      case 'lightbake': return <LightBakePanel key={snapshot?.graphDocument?.epoch} scope={snapshot?.graphDocument}/>;
      case 'roads': return <RoadsPanel key={snapshot?.graphDocument?.epoch} scope={snapshot?.graphDocument} advanced={<ToolPanel panel={panel} snapshot={snapshot} commitSnapshot={ctx.commitSnapshot}/>}/>;
      case 'overlays': return <OverlayPlacement selectionKey={JSON.stringify([snapshot?.selectedIds,snapshot?.scene.entities.filter(e=>e.visible===false).map(e=>e.id),snapshot?.project.historyVersion])} key={snapshot?.graphDocument?.epoch} scope={snapshot?.graphDocument} tools={<ToolPanel panel={panel} snapshot={snapshot} commitSnapshot={ctx.commitSnapshot}/>}/>;
      case 'terrain': case 'water': case 'tiles': case 'generate':
      case 'models':
      case 'fields': case 'physis': case 'raid': case 'haptics': case 'voice_chat': case 'lockstep': case 'online': case 'liqua': case 'playtest': case 'mods': case 'modeling':
      case 'model_anim':
        return <ToolPanel panel={panel} snapshot={snapshot} commitSnapshot={ctx.commitSnapshot} natureRoute={panel==='physis'?ctx.natureRoute:undefined} animationRoute={panel==='modeling'?ctx.animationRoute:undefined} openAttachments={()=>ctx.showPanel('attachments')}/>;
      case 'fx_functions': return <SpectraGpuFiles key={snapshot?.project.path} project={snapshot?.project.path??''}
        tools={<ToolPanel panel={panel} snapshot={snapshot} commitSnapshot={ctx.commitSnapshot}/>}/>;
      case 'effects': return <EffectsPanel key={snapshot?.project.path} project={snapshot?.project.path ?? ''}
        tools={<ToolPanel panel={panel} snapshot={snapshot} commitSnapshot={ctx.commitSnapshot}/>}/>;
      case 'project_import': return <ProjectImportPanel commitSnapshot={ctx.commitSnapshot} showAgent={()=>ctx.showPanel('agent')}
        tools={snapshot?.project.path && <ToolPanel panel={panel} snapshot={snapshot} commitSnapshot={ctx.commitSnapshot}/>}/>;
      case 'balance': return <DifficultyPanel key={snapshot?.project.path} project={snapshot?.project.path ?? ''}
        advanced={<ToolPanel panel={panel} snapshot={snapshot} commitSnapshot={ctx.commitSnapshot}/>}/>;
      case 'branding': return <BrandingPanel key={snapshot?.project.path} project={snapshot?.project.path ?? ''} advanced={<ToolPanel panel={panel} snapshot={snapshot} commitSnapshot={ctx.commitSnapshot}/>}/>;
      case 'anim_assets': return <AnimationAssetsPanel key={snapshot?.project.path} project={snapshot?.project.path??''} tools={<ToolPanel panel={panel} snapshot={snapshot} commitSnapshot={ctx.commitSnapshot}/>}/>;
      case 'actor': return <LensCameraPanel actorSession={!!snapshot?.project.actorSession} openScene={()=>ctx.showPanel('scene')} key={snapshot?.project.path} project={snapshot?.project.path??''} operations={<ToolPanel panel={panel} snapshot={snapshot} commitSnapshot={ctx.commitSnapshot}/>}/>;
      case 'anim_graph': case 'anim_rig': return <AnimationGraphPanel historyVersion={snapshot?.project.historyVersion} openAttachments={()=>ctx.showPanel('attachments')} route={ctx.graphRoute(panel)} key={panel+snapshot?.project.path} rigMode={panel==='anim_rig'} projectPath={snapshot?.project.path??''} tools={<ToolPanel panel={panel} snapshot={snapshot} commitSnapshot={ctx.commitSnapshot}/>}/>;
      case 'fx_library': return <SpectraLibraryPanel key={snapshot?.project.path ?? ''} projectPath={snapshot?.project.path ?? ''} showPanel={ctx.showPanel}/>;
      case 'fx_graph': return <SpectraDataInterfacesPanel key={snapshot?.project.path} projectPath={snapshot?.project.path ?? ''}
        onSaved={()=>void invoke('studio.snapshot',{}).then(ctx.commitSnapshot).catch(()=>{})}/>;
      case 'fog': return <FogPanel playing={!!ctx.playing} openGame={()=>ctx.showPanel('game')} snapshot={snapshot} commitSnapshot={ctx.commitSnapshot}/>;
      case 'scripts': return <ScriptsPanel key={snapshot?.project.path} location={ctx.scriptLocation} consumeLocation={ctx.consumeScriptLocation} playing={!!ctx.playing} snapshot={snapshot} commitSnapshot={ctx.commitSnapshot}/>;
      case 'input': return <InputPanel snapshot={snapshot} commitSnapshot={ctx.commitSnapshot}/>;
      case 'stats': return <StatsPanel snapshot={snapshot}/>;
      case 'attachments': return <AttachmentsPanel snapshot={snapshot}/>;
      case 'extensions': return <ExtensionsPanel snapshot={snapshot} commitSnapshot={ctx.commitSnapshot} showPanel={ctx.showPanel}/>;
      case 'frame_capture': return <FrameCapturePanel key={snapshot?.project.path} snapshot={snapshot}/>;
      case 'texture_resources': return <TextureResourcesPanel key={snapshot?.project.path} snapshot={snapshot}/>;
      case 'snapshot_diff': return <SnapshotDiffPanel key={snapshot?.project.path} snapshot={snapshot}/>;
      case 'agent': return <AgentPanel key={snapshot?.project.path} snapshot={snapshot} commitSnapshot={ctx.commitSnapshot}/>;
      case 'asset_audit': return <AuditPanel snapshot={snapshot} commitSnapshot={ctx.commitSnapshot}/>;
      case 'history':
        return <HistoryPanel snapshot={snapshot} commitSnapshot={ctx.commitSnapshot}/>;
      case 'markup_history':
        return <MarkupHistoryPanel key={snapshot?.project.path??''} project={snapshot?.project.path??''} connected={connected} showAgent={()=>ctx.showPanel('agent')}/>;
      case 'build':
        return <BuildPanel snapshot={snapshot} commitSnapshot={ctx.commitSnapshot}/>;
      case 'rules':
        return <RulesPanel openActorSettings={snapshot?.project.actorSession ? () => ctx.showPanel('actor') : undefined} key={snapshot?.project.path} projectPath={snapshot?.project.path ?? ''} historyVersion={snapshot?.project.historyVersion} onChanged={() => void invoke('studio.snapshot', {}).then(ctx.commitSnapshot).catch(() => {})}/>;
      case 'scene': return <ScenePanel key={snapshot?.project.path} ctx={ctx}/>;
      case 'console':
        return <ConsolePanel openScript={ctx.openScript} key={snapshot?.project.path} project={snapshot?.project.path ?? ''} logs={snapshot?.logs ?? []} scriptErrors={ctx.scriptErrors} select={id => select(id)}/>;
      case 'lighting':
        return <LightingPanel dirty={!!snapshot?.project.dirty} saveMap={async()=>ctx.commitSnapshot(await invoke('studio.save',{}))} openScene={()=>ctx.showPanel('scene')} documentEpoch={snapshot?.graphDocument?.epoch} key={JSON.stringify([snapshot?.project.path,snapshot?.graphDocument?.epoch])} projectPath={snapshot?.project.path ?? ''} selectedId={snapshot?.selectedId ?? null} onSelect={select}/>;
      case 'materials':
        return <MaterialsPanel documentEpoch={snapshot?.graphDocument?.epoch} projectPath={snapshot?.project.path ?? ''}
          previewMaterial={snapshot?.previewMaterial} openTextureGraph={()=>ctx.showPanel('texture_graph')}/>;
      case 'texture_graph':
        return <MaterialsPanel documentEpoch={snapshot?.graphDocument?.epoch} textureOnly projectPath={snapshot?.project.path ?? ''} previewMaterial={snapshot?.previewMaterial}/>;
      case 'shader_graph':
        return <ShaderGraphPanel mapPath={snapshot?.graphDocument?.mapPath} key={JSON.stringify([snapshot?.project.path,snapshot?.graphDocument?.epoch])} documentEpoch={snapshot?.graphDocument?.epoch} projectPath={snapshot?.project.path ?? ''}/>;
      case 'project': return <ProjectPanel key={snapshot?.project.path} {...ctx}/>;
      case 'facial_rig':
        return <FacialRigPanel projectPath={snapshot?.project.path ?? ''}/>;
      case 'runtime': return <RuntimePanel snapshot={snapshot}/>;
      case 'nereid_flow': return <NereidFlowPanel snapshot={snapshot}/>;
      case 'wind': return <WindPanel snapshot={snapshot}/>;
      case 'caverns': return <CavernsPanel snapshot={snapshot} commitSnapshot={ctx.commitSnapshot}/>;
      case 'terraweave_generator': return <TerraweaveGeneratorPanel snapshot={snapshot} commitSnapshot={ctx.commitSnapshot}/>;
      case 'building_generator': return <BuildingGeneratorPanel snapshot={snapshot} showPanel={ctx.showPanel} commitSnapshot={ctx.commitSnapshot}/>;
      case 'catalog': return <CatalogPanel snapshot={snapshot}/>;
      case 'static_geometry': return <StaticGeometryPanel key={JSON.stringify([snapshot?.project.path,snapshot?.graphDocument?.epoch])} projectPath={snapshot?.project.path ?? ''} document={snapshot?.graphDocument}/>;
      case 'feature_readiness': return <FeatureReadinessPanel connected={connected}/>;
      case 'world_explorer': return <WorldExplorerPanel snapshot={snapshot}/>;
      case 'simulation_profiler': return <SimulationProfilerPanel snapshot={snapshot}/>;
      case 'compute_profiler': return <ComputeProfilerPanel snapshot={snapshot}/>;
      case 'device_telemetry': return <DeviceTelemetryPanel snapshot={snapshot}/>;
      case 'collab': return <CollabPanel snapshot={snapshot}/>;
      case 'neural_models': return <NeuralModelsPanel key={snapshot?.project.path} projectPath={snapshot?.project.path ?? ''}/>;
      case 'localization': return <LocalizationPanel snapshot={snapshot}/>;
      case 'time_travel': return <TimeTravelPanel snapshot={snapshot}/>;
      case 'world_persistence': return <WorldPersistencePanel projectPath={snapshot?.project.path ?? ''}/>;
      case 'project_data': return <ProjectDataPanel snapshot={snapshot}/>;
      case 'plugin_manager': return <PluginManagerPanel key={snapshot?.project.path} projectPath={snapshot?.project.path ?? ''}/>;
      case 'motion_director': return <MotionDirectorPanel key={snapshot?.project.path} projectPath={snapshot?.project.path ?? ''} showPanel={ctx.showPanel}/>;
      case 'video_mocap': return <VideoMocapPanel key={snapshot?.project.path} projectPath={snapshot?.project.path ?? ''} showPanel={ctx.showPanel}/>;
      case 'video': return <VideoPanel key={snapshot?.project.path} projectPath={snapshot?.project.path ?? ''}/>;
      case 'splats': return <SplatPanel key={JSON.stringify([snapshot?.project.path, snapshot?.graphDocument?.epoch])}
        projectPath={snapshot?.project.path ?? ''} epoch={snapshot?.graphDocument?.epoch}/>;
      case 'sound_generator': return <SoundGeneratorPanel key={snapshot?.project.path} projectPath={snapshot?.project.path ?? ''}/>;
      case 'speech': return <SpeechPanel key={snapshot?.project.path} projectPath={snapshot?.project.path ?? ''}/>;
      case 'pulse_profiler': return <PulseProfilerPanel snapshot={snapshot}/>;
      // AI_PANEL_CASES: add new panel renderers above this line.
      case 'game': return <GamePanel {...ctx}/>;
      case 'animation': return <AnimationTimeline key={snapshot?.project.path} route={ctx.animationRoute} snapshot={snapshot} showPanel={ctx.showPanel}/>;
    }
}
