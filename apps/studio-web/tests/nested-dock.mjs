import test from 'node:test';
import assert from 'node:assert/strict';
import {
  STUDIO_PANELS, STUDIO_PANEL_TITLES, STUDIO_PANEL_HOME, defaultDockTree, dockStacks, findDockStack, panelStack,
  retainsExpandedStack, normalizeDockTree, moveTab, closeTab, reopenTab, activateTab,
  resizeDockSplit, splitDockRoot, splitDockStack, migrateDockV2, isPluginPanel
} from '../src/nestedDock.ts';

const onDemandPanels=['plugin_manager','catalog','terraweave_generator','texture_graph','project_data','ai_graph','motion_director','compute_profiler','pulse_profiler','localization','time_travel','sound_generator','collab','device_telemetry','neural_models','video_mocap','video','voice_chat','splats','speech'];
const defaultPanels=STUDIO_PANELS.filter(p=>!onDemandPanels.includes(p)).sort();

test('default tree has 4 nested stacks and exactly one copy of each default panel',()=>{
  const t=defaultDockTree();const s=dockStacks(t);
  assert.equal(s.length,4);
  assert.deepEqual(s.flatMap(x=>x.tabs).sort(),defaultPanels);
  for (const panel of defaultPanels) assert.equal(panelStack(t,panel),STUDIO_PANEL_HOME[panel]);
  assert.equal(panelStack(t,'scene'),'dock-center');
  assert.equal(panelStack(t,'assets'),'dock-bottom');
  assert.deepEqual(findDockStack(t,'dock-left')?.tabs,['hierarchy','project']);
  assert.deepEqual(findDockStack(t,'dock-bottom')?.tabs,['assets','console','agent','frame_capture','texture_resources','simulation_profiler']);
});
test('maximized stack stays expanded when switching sibling tabs and releases on layout changes',()=>{
  const tree=defaultDockTree(), stack='dock-bottom';
  const switched=activateTab(tree,stack,'console');
  assert.ok(retainsExpandedStack(tree.root,switched.root,stack));
  assert.equal(retainsExpandedStack(tree.root,closeTab(switched,'assets').root,stack),false);
  assert.equal(retainsExpandedStack(tree.root,activateTab(switched,'dock-left','project').root,stack),false);
});
test('on-demand tools reopen in their registered home exactly once',()=>{
  let t=defaultDockTree();
  for(const p of onDemandPanels){
    assert.equal(panelStack(t,p),null);
    t=reopenTab(t,p);t=reopenTab(t,p);
    assert.equal(panelStack(t,p),STUDIO_PANEL_HOME[p]);
    assert.equal(findDockStack(t,STUDIO_PANEL_HOME[p]).active,p);
    assert.equal(dockStacks(t).flatMap(s=>s.tabs).filter(x=>x===p).length,1);
  }
  assert.deepEqual(dockStacks(t).flatMap(s=>s.tabs).sort(),[...STUDIO_PANELS].sort());
});
test('move reorders within a tab stack',()=>{
  const t=moveTab(defaultDockTree(),'animation','dock-center','scene');
  assert.deepEqual(findDockStack(t,'dock-center').tabs,['animation','scene','game','materials','facial_rig','shader_graph','anim_graph','anim_rig','rules','build','scripts','snapshot_diff','feature_readiness','overlays','markup_history']);
  assert.equal(findDockStack(t,'dock-center').active,'animation');
});
test('dragging panels across stacks retains identity',()=>{
  const t=moveTab(defaultDockTree(),'inspector','dock-bottom');
  assert.equal(panelStack(t,'inspector'),'dock-bottom');
  assert.deepEqual(findDockStack(t,'dock-right').tabs,findDockStack(defaultDockTree(),'dock-right').tabs.filter(id=>id!=='inspector'));
});
test('closing and reopening recreates a panel only once',()=>{
  let t=closeTab(defaultDockTree(),'scene');
  assert.equal(panelStack(t,'scene'),null);
  t=reopenTab(t,'scene');t=reopenTab(t,'scene');
  assert.equal(dockStacks(t).flatMap(s=>s.tabs).filter(x=>x==='scene').length,1);
});
test('nested split adds a stack to left edge and preserves panels',()=>{
  const base=defaultDockTree();const t=splitDockStack(base,'inspector','dock-center','left');
  assert.equal(dockStacks(t).length,5);
  assert.deepEqual(dockStacks(t).flatMap(s=>s.tabs).sort(),dockStacks(base).flatMap(s=>s.tabs).sort());
  assert.equal(panelStack(base,'inspector'),'dock-right');
});
test('window edge dock lifts a bottom tab into a full-height column',()=>{
  const t=splitDockRoot(defaultDockTree(),'assets','left');
  assert.equal(t.root.kind,'split');
  assert.equal(t.root.axis,'horizontal');
  assert.equal(t.root.first.kind,'stack');
  assert.deepEqual(t.root.first.tabs,['assets']);
  assert.equal(panelStack(t,'assets'),t.root.first.id);
  assert.equal(panelStack(t,'console'),'dock-bottom');
  assert.equal(dockStacks(t).flatMap(s=>s.tabs).filter(x=>x==='assets').length,1);
  assert.equal(dockStacks(t).flatMap(s=>s.tabs).length,dockStacks(defaultDockTree()).flatMap(s=>s.tabs).length);
});
test('window edge dock refuses the only remaining tab',()=>{
  const only={version:3,root:{kind:'stack',id:'dock-center',tabs:['scene'],active:'scene'}};
  assert.deepEqual(splitDockRoot(only,'scene','right'),normalizeDockTree(only));
});
test('sole tab can still dock onto another stack',()=>{
  const base=closeTab(closeTab(closeTab(closeTab(closeTab(defaultDockTree(),'assets'),'agent'),'frame_capture'),'texture_resources'),'simulation_profiler');
  const t=splitDockStack(base,'console','dock-center','left');
  assert.equal(panelStack(t,'console')!=='dock-bottom',true);
  assert.equal(dockStacks(t).flatMap(s=>s.tabs).filter(x=>x==='console').length,1);
});
test('cannot split away sole tab from its own stack',()=>{
  const base=closeTab(closeTab(closeTab(closeTab(closeTab(defaultDockTree(),'assets'),'agent'),'frame_capture'),'texture_resources'),'simulation_profiler');
  const t=splitDockStack(base,'console','dock-bottom','bottom');
  assert.deepEqual(t,base);
});
test('split every direction and preserve first stack',()=>{
  for(const side of ['left','right','top','bottom']) {
    const t=splitDockStack(defaultDockTree(),'assets','dock-center',side);
    assert.equal(dockStacks(t).length,5);
    assert.equal(dockStacks(t).flatMap(s=>s.tabs).filter(x=>x==='assets').length,1);
  }
});
test('resize ratio clamps and ignores nonfinite',()=>{
  let t=resizeDockSplit(defaultDockTree(),'root',1e3);
  assert.equal(t.root.ratio,.88);
  t=resizeDockSplit(t,'root',NaN);
  assert.equal(t.root.ratio,.88);
});
test('activate tab does not create a ghost panel',()=>{
  let t=activateTab(defaultDockTree(),'dock-left','scene');
  assert.equal(findDockStack(t,'dock-left').active,'hierarchy');
  t=activateTab(t,'dock-left','project');
  assert.equal(findDockStack(t,'dock-left').active,'project');
});
test('normalization guards malformed nodes, dup tabs and invalid ratios',()=>{
  const t=normalizeDockTree({root:{kind:'split',id:'root',axis:'horizontal',ratio:Infinity,
    first:{kind:'stack',id:'same',tabs:['scene','scene','BAD'],active:'BAD'},
    second:{kind:'stack',id:'same',tabs:['scene','assets'],active:'assets'}}});
  assert.equal(t.root.ratio,.5);
  const stacks=dockStacks(t);
  assert.notEqual(stacks[0].id,stacks[1].id);
  assert.deepEqual(stacks[0].tabs,['scene']);
  assert.deepEqual(stacks[1].tabs,['assets']);
});
test('migration from v2 preserves tabs and active',()=>{
  const layout=migrateDockV2({areas:{left:['assets'],center:['scene'],right:['inspector'],bottom:[]},
    active:{left:'assets',center:'scene',right:'inspector'},leftSize:300,rightSize:280,bottomSize:220});
  assert.equal(findDockStack(layout,'dock-left').active,'assets');
  assert.equal(findDockStack(layout,'dock-center').active,'scene');
  assert.equal(findDockStack(layout,'dock-bottom'),null);
});

test('AI panel registry metadata matches every registered panel',()=>{
  assert.deepEqual(Object.keys(STUDIO_PANEL_TITLES).filter(k=>!isPluginPanel(k)).sort(),[...STUDIO_PANELS].sort());
  assert.deepEqual(Object.keys(STUDIO_PANEL_HOME).sort(),[...STUDIO_PANELS].sort());
  assert.equal(STUDIO_PANEL_TITLES['plugin:human-creator/creator'],'Character Creator');
  assert.equal(STUDIO_PANEL_HOME.scene,'dock-center');
});

test('moving a last tab prunes the source split and expands its neighbor',()=>{
  const t=moveTab(closeTab(defaultDockTree(),'project'),'hierarchy','dock-center');
  assert.equal(findDockStack(t,'dock-left'),null);
  assert.equal(dockStacks(t).length,3);
  assert.equal(t.root.first.id,'split-body-right');
});
test('closing last right panels removes their obsolete split',()=>{
  let t=closeTab(defaultDockTree(),'inspector');
  assert.ok(findDockStack(t,'dock-right'));
  t=closeTab(closeTab(closeTab(t,'lighting'),'runtime'),'nereid_flow');
  assert.ok(findDockStack(t,'dock-right'));
  t=closeTab(closeTab(t,'wind'),'history');
  for(const tool of [...findDockStack(t,'dock-right').tabs]) t=closeTab(t,tool);
  assert.equal(findDockStack(t,'dock-right'),null);
  assert.equal(dockStacks(t).length,3);
});
test('reopening Inspector restores pruned right-hand dock',()=>{
  let t=defaultDockTree();
  for(const tool of [...findDockStack(t,'dock-right').tabs]) t=closeTab(t,tool);
  assert.equal(findDockStack(t,'dock-right'),null);
  t=reopenTab(t,'inspector','dock-right');
  assert.equal(panelStack(t,'inspector'),'dock-right');
  assert.equal(dockStacks(t).length,4);
});
test('reopening Assets restores pruned bottom dock',()=>{
  let t=closeTab(closeTab(closeTab(defaultDockTree(),'assets'),'console'),'agent');t=closeTab(closeTab(closeTab(t,'frame_capture'),'texture_resources'),'simulation_profiler');
  assert.equal(findDockStack(t,'dock-bottom'),null);
  t=reopenTab(t,'assets','dock-bottom');
  assert.equal(panelStack(t,'assets'),'dock-bottom');
  assert.equal(t.root.axis,'vertical');
  assert.equal(t.root.second.id,'dock-bottom');
});
test('when all tabs closed a single empty center stack allows reopening',()=>{
  let t=defaultDockTree();
  for(const name of STUDIO_PANELS)t=closeTab(t,name);
  assert.equal(dockStacks(t).length,1);
  assert.deepEqual(dockStacks(t)[0].tabs,[]);
  t=reopenTab(t,'scene','dock-center');
  assert.equal(panelStack(t,'scene'),'dock-center');
});
test('old saved empty leaves are compacted upon restoration',()=>{
  const t=normalizeDockTree({root:{kind:'split',id:'outer',axis:'horizontal',ratio:.3,
    first:{kind:'stack',id:'empty',tabs:[],active:null},
    second:{kind:'stack',id:'dock-center',tabs:['scene'],active:'scene'}}});
  assert.equal(t.root.id,'dock-center');
});

test('Add Tab drops a closed panel into the stack that was clicked',()=>{
  const closed=closeTab(defaultDockTree(),'assets');
  assert.equal(panelStack(closed,'assets'),null);
  const added=moveTab(closed,'assets','dock-left');
  assert.equal(panelStack(added,'assets'),'dock-left');
  assert.equal(findDockStack(added,'dock-left')?.active,'assets');
});

test('saved layouts with the old built-in Human Creator windows open the plugin windows',()=>{
  const legacy={version:3,root:{kind:'split',id:'root',axis:'horizontal',ratio:.5,
    first:{kind:'stack',id:'dock-center',tabs:['human_creator','human_appearance','scene'],active:'human_appearance'},
    second:{kind:'stack',id:'dock-right',tabs:['inspector'],active:'inspector'}}};
  const t=normalizeDockTree(legacy);
  assert.deepEqual(findDockStack(t,'dock-center').tabs,['plugin:human-creator/creator','plugin:human-creator/appearance','scene']);
  assert.equal(findDockStack(t,'dock-center').active,'plugin:human-creator/appearance');
  assert.ok(!STUDIO_PANELS.includes('human_creator') && !STUDIO_PANELS.includes('human_appearance'));
});

test('character studio opens Creator with embedded preview in the central stack',async()=>{
  const {characterDockTree}=await import('../src/nestedDock.ts');
  const t=normalizeDockTree(characterDockTree());
  assert.equal(panelStack(t,'plugin:human-creator/creator'),'dock-center');
  assert.equal(findDockStack(t,'dock-left').active,'hierarchy');
  assert.equal(findDockStack(t,'dock-center').active,'plugin:human-creator/creator');
  assert.equal(findDockStack(t,'dock-bottom'),null);
  assert.equal(panelStack(t,'assets'),null);
});

import {dockTarget,placePanel,panelBounds,windowHandles} from '../src/dockPlacement.ts';

const body={left:0,top:44,width:1440,height:830};
const right={left:1140,top:44,width:300,height:605,id:'dock-right',barBottom:73,stripLeft:1141,stripRight:1409,
  tabs:[{panel:'inspector',left:1141,right:1231},{panel:'history',left:1231,right:1315}]};
const aim=(x,y)=>dockTarget(body,[right],x,y);
test('top tab strip wins over the window edge and inserts on either side of a tab',()=>{
  const tree=defaultDockTree();
  for(const [x,before,line] of [[1163,'inspector',1143],[1216,'history',1231],[1272,'history',1231],[1308,undefined,1315],[1370,undefined,1315]]){
    const t=aim(x,60);
    assert.equal(t.kind,'insert');
    assert.equal(t.before,before);
    assert.equal(t.marker.left+1.5,line);
  }
  const moved=placePanel(tree,'project',aim(1163,60));
  assert.equal(dockStacks(moved).length,4);
  assert.deepEqual(findDockStack(moved,'dock-right').tabs.slice(0,2),['project','inspector']);
});
test('dropping on self, its existing seam, or its own body never reorders tabs',()=>{
  const tree=defaultDockTree();
  for(const target of [aim(1163,61),{kind:'insert',stack:'dock-right',before:'lighting'},aim(1260,350)])
    assert.equal(placePanel(tree,'inspector',target),tree);
  assert.deepEqual(moveTab(tree,'inspector','dock-right','inspector'),tree);
  assert.equal(aim(1215,287).kind,'merge');
  assert.equal(aim(1138,400),null);
  assert.equal(aim(1442,180),null);
});
test('narrow edge bands split the intended panel and corners choose the closest edge',()=>{
  for(const [x,y,edge] of [[1147,124,'left'],[1436,192,'right'],[1166,78,'top'],[1250,645,'bottom']]){
    assert.deepEqual(aim(x,y),{kind:'split',edge,stack:'dock-right'});
  }
  assert.equal(aim(1209,288).kind,'merge');
  const tiny={...right,width:184,height:134};
  assert.equal(dockTarget(body,[tiny],1143,84).kind,'merge');
});
test('only explicit window grips request outer splits; collapsed shelf accepts a new tab',()=>{
  for(const [edge,b] of Object.entries(windowHandles(body))){
    assert.deepEqual(dockTarget(body,[],b.left+b.width/2,b.top+b.height/2),{kind:'workspace',edge});
  }
  const lower={...right,id:'dock-bottom',top:843,height:31,left:0,width:1440,barBottom:872,stripLeft:0,tabs:[]};
  const target=dockTarget(body,[lower],72,870);
  assert.equal(target.kind,'insert');
  const next=placePanel(defaultDockTree(),'project',target);
  assert.equal(findDockStack(next,'dock-bottom').active,'project');
  assert.ok(panelBounds(next,'project',body,true).height>150);
});
test('preview accounts for the closed shelf and a disappearing source stack',()=>{
  const tree=defaultDockTree();
  assert.equal(panelBounds(tree,'assets',body,true).height,31);
  assert.equal(panelBounds(tree,'scene',body,true).height,799);
  const two={version:3,root:{kind:'split',id:'s',axis:'horizontal',ratio:.35,
    first:{kind:'stack',id:'a',tabs:['project'],active:'project'},
    second:{kind:'stack',id:'b',tabs:['scene'],active:'scene'}}};
  assert.deepEqual(panelBounds(placePanel(two,'project',{kind:'merge',stack:'b'}),'project',body,false),body);
  const next=placePanel(two,'project',{kind:'split',stack:'b',edge:'right'});
  assert.deepEqual(panelBounds(next,'project',body,false),{left:723,top:44,width:717,height:830});
});
test('exceeding saved layout depth cannot replace a custom workspace with defaults',()=>{
  let tree=defaultDockTree();
  for(let i=0;i<5;i++)tree=splitDockStack(tree,findDockStack(tree,'dock-center').tabs[1],'dock-center','left');
  assert.equal(dockStacks(tree).length,9);
  assert.equal(splitDockStack(tree,'project','dock-center','bottom'),tree);
  assert.equal(splitDockRoot(tree,'project','top'),tree);
});
