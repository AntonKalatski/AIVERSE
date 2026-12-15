/** One exhaustive category per panel, independent of dock layout and workspace. */
import { STUDIO_PANELS, STUDIO_PANEL_TITLES, type StudioPanel } from './nestedDock.ts';

export const WINDOW_GROUPS = [
  ['scene', 'Scene & Editing'],
  ['world', 'World & Terrain'],
  ['render', 'Rendering & Materials'],
  ['fx', 'Effects & Environment'],
  ['animation', 'Animation & Rigging'],
  ['character', 'Characters'],
  ['assets', 'Assets & Modeling'],
  ['gameplay', 'Gameplay & Logic'],
  ['runtime', 'Runtime & Diagnostics'],
  ['project', 'Project & Publishing'],
] as const;
export type WindowGroup = typeof WINDOW_GROUPS[number][0];

// Adding a panel to STUDIO_PANELS requires choosing its category here.
export const PANEL_WINDOW_GROUP: Record<StudioPanel, WindowGroup> = {
  scene: 'scene', hierarchy: 'scene', inspector: 'scene', history: 'scene', collab: 'scene',
  terrain: 'world', water: 'world', nereid_flow: 'world', roads: 'world',
  tiles: 'world', fog: 'world', generate: 'world', fields: 'world', liqua: 'world',
  building_generator: 'world', feature_readiness: 'project', terraweave_generator: 'world', caverns: 'world', world_explorer: 'world', world_persistence: 'world',
  materials: 'render', lighting: 'render', shader_graph: 'render', texture_graph: 'render',
  postfx: 'render', lightbake: 'render', texture_resources: 'render', video: 'render', splats: 'render',
  effects: 'fx', fx_graph: 'fx', fx_library: 'fx', fx_functions: 'fx', wind: 'fx',
  animation: 'animation', anim_assets: 'animation', anim_graph: 'animation',
  anim_rig: 'animation', motion_director: 'animation', video_mocap: 'animation', model_anim: 'animation', attachments: 'animation',
  facial_rig: 'character',
  assets: 'assets', static_geometry: 'assets', models: 'assets', modeling: 'assets', asset_audit: 'assets', catalog: 'assets',
  rules: 'gameplay', scripts: 'gameplay', input: 'gameplay', overlays: 'gameplay',
  physis: 'gameplay', online: 'gameplay', actor: 'gameplay', raid: 'gameplay', balance: 'gameplay', haptics: 'gameplay', voice_chat: 'gameplay', sound_generator: 'gameplay', speech: 'gameplay', lockstep: 'gameplay', playtest: 'gameplay', mods: 'gameplay', ai_graph: 'gameplay',
  game: 'runtime', runtime: 'runtime', console: 'runtime', stats: 'runtime',
  frame_capture: 'runtime', simulation_profiler: 'runtime', compute_profiler: 'runtime', pulse_profiler: 'runtime', device_telemetry: 'runtime', neural_models: 'runtime', time_travel: 'runtime', localization: 'project', snapshot_diff: 'runtime', agent: 'runtime', markup_history: 'runtime',
  plugin_manager: 'project', project_data: 'project', project: 'project', build: 'project', branding: 'project', project_import: 'project', extensions: 'project',
};

export function windowPanelGroups() {
  return WINDOW_GROUPS.map(([id, title]) => ({
    id, title,
    panels: STUDIO_PANELS.filter(panel => PANEL_WINDOW_GROUP[panel] === id)
      .sort((a, b) => STUDIO_PANEL_TITLES[a].localeCompare(STUDIO_PANEL_TITLES[b], 'en')),
  }));
}
