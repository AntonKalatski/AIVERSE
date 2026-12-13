import test from 'node:test';
import assert from 'node:assert/strict';
import {safeAssetPath,assetKind,assetFolders,childFolders,visibleAssetFiles,assetBreadcrumbs} from '../src/assetTree.ts';

const assets=[
  {path:'Content/Environment/Ruins/Arch.fbx',bytes:1024},
  {path:'Content/Environment/Ruins/Moss.png',bytes:200},
  {path:'Content/Characters/Player.glb',bytes:20},
  {path:'game.json',bytes:56}
];
test('folder tree comes only from actual native file paths',()=>{
  const folders=assetFolders(assets);
  assert.deepEqual(folders.map(f=>f.path),[
    'Content','Content/Characters','Content/Environment','Content/Environment/Ruins']);
  assert.equal(folders.find(f=>f.path==='Content')?.count,3);
  assert.deepEqual(childFolders(folders,'Content').map(f=>f.name),['Characters','Environment']);
});
test('folder navigation shows immediate files and children, global search is explicit',()=>{
  assert.deepEqual(visibleAssetFiles(assets,'','').map(f=>f.path),['game.json']);
  assert.deepEqual(visibleAssetFiles(assets,'Content/Environment/Ruins','').map(f=>f.path),
    ['Content/Environment/Ruins/Arch.fbx','Content/Environment/Ruins/Moss.png']);
  assert.equal(visibleAssetFiles(assets,'','moss').length,1);
  assert.equal(visibleAssetFiles(assets,'','missing').length,0);
});
test('renderer receives only normalized relative paths and blocks traversal',()=>{
  for(const input of ['/etc/passwd','../secret','Content/../foo','C:/Users/secret',
     'Content//bad','Content/./bad','', 'a\0b'])
    assert.equal(safeAssetPath(input),null);
  assert.equal(safeAssetPath('Content\\Art\\Steel.png'),'Content/Art/Steel.png');
});
test('file categories are stable and do not fake thumbnails',()=>{
  assert.equal(assetKind('Moss.png'),'image');
  assert.equal(assetKind('tree.glb'),'model');
  assert.equal(assetKind('sound.ogg'),'audio');
  assert.equal(assetKind('game.json'),'code');
  assert.equal(assetKind('materials/sg_brass.material.json'),'material');
  assert.equal(assetKind('unknown.xyz'),'document');
});
test('breadcrumbs are derived without new filesystem access',()=>{
  assert.deepEqual(assetBreadcrumbs('Content/Environment/Ruins'),[
    {name:'content',path:''},{name:'Content',path:'Content'},
    {name:'Environment',path:'Content/Environment'},
    {name:'Ruins',path:'Content/Environment/Ruins'}
  ]);
});

test('Assets breadcrumb root represents actual lower-case content directory',()=>{
  assert.deepEqual(assetBreadcrumbs(''),[{name:'content',path:''}]);
  assert.deepEqual(assetBreadcrumbs('Models/Characters'),[
    {name:'content',path:''},
    {name:'Models',path:'Models'},
    {name:'Characters',path:'Models/Characters'}
  ]);
});
test('content-relative root shows top-level imported assets without a content/ prefix',()=>{
  const listed=[
    {path:'textures/rock.png',bytes:10},
    {path:'rock.glb',bytes:99},
    {path:'models/tank.fbx',bytes:400}
  ];
  assert.deepEqual(visibleAssetFiles(listed,'','').map(x=>x.path),['rock.glb']);
  assert.deepEqual(assetFolders(listed).map(x=>x.path),['models','textures']);
  assert.deepEqual(visibleAssetFiles(listed,'textures','').map(x=>x.path),['textures/rock.png']);
  assert.equal(visibleAssetFiles(listed,'','tank').length,1);
});

import {selectFolders,folderUnion} from '../src/assetTree.ts';
test('folder ranges keep their anchor, toggle removes, extend merges',()=>{
  const order=['A','A/B','C','D'];
  const first=selectFolders({paths:[],anchor:''},'C',order,'replace');
  const range=selectFolders(first,'A',order,'range');
  assert.deepEqual(range.paths,['A','A/B','C']);
  assert.deepEqual(selectFolders(range,'D',order,'range').paths,['C','D']);
  const extended=selectFolders(range,'D',order,'extend');
  assert.deepEqual(selectFolders(extended,'A/B',order,'toggle').paths,['A','C','D']);
  assert.deepEqual(selectFolders(first,'C',order,'toggle').paths,[]);
  assert.equal(selectFolders(range,'missing',order,'range'),range);
});
test('multi-folder results include descendants once, respect segments, scope search and reject traversal',()=>{
  const fs=['a/x','a/b/y','a/b/y','ab/z','c/Y','c/../bad','top'].map(path=>({path,bytes:0}));
  const list=(paths,q='')=>folderUnion(fs,paths,q).map(a=>a.path);
  assert.deepEqual(list(['a','a/b']),['a/b/y','a/x']);
  assert.deepEqual(list(['a','c'],'y'),['a/b/y','c/Y']);
  assert.equal(list(['','c']).length,5);
  assert.deepEqual(list([]),[]);
});

import {compatibleMesh,projectFile,materialId,rendererReference} from '../src/referenceLogic.ts';
test('property references resolve project paths or GUIDs and reject ambiguous short names',()=>{
  const files=[{path:'a/rock.glb',guid:'first'},{path:'b/rock.glb',guid:'second'},{path:'b/arch.gltf'}];
  assert.equal(projectFile(files,'content/a/rock.glb'),files[0]);
  assert.equal(projectFile(files,'aiverse-asset:b/rock.glb'),files[1]);
  assert.equal(projectFile(files,'second'),files[1]);
  assert.equal(projectFile(files,'arch.gltf'),files[2]);
  assert.equal(projectFile(files,'rock.glb'),undefined);
  assert.equal(projectFile(files,'../a/rock.glb'),undefined);
  assert.equal(compatibleMesh(files[0]),true);
  assert.equal(compatibleMesh({path:'test.fbx'}),false);
  assert.equal(compatibleMesh({path:'test.png'}),false);
});
test('material field uses the indexed identity even for a renamed file',()=>{
  const data={library:{stone:{},sand:{}},files:{stone:'content/surfaces/stone~1.material.json'}};
  assert.equal(materialId(data,'surfaces/stone~1.material.json',true),'stone');
  assert.equal(materialId(data,'stone'),'stone');
  assert.equal(materialId(data,'sand',true),undefined);
  assert.equal(materialId(data,'surfaces/stone.material.json',true),undefined);
  assert.equal(materialId(data,'constructor'),undefined);
});
test('a hierarchy drop copies a compatible slot without guessing between materials',()=>{
  const properties=[{key:'asset',reference:'mesh',value:'content/a.glb'},
    {key:'material:a',reference:'material',value:'sand'},{key:'material:b',reference:'material',value:'stone'}];
  const components=[{id:'MeshRenderer',properties}];
  assert.equal(rendererReference(components,'asset'),'content/a.glb');
  assert.equal(rendererReference(components,'material:b'),'stone');
  assert.equal(rendererReference(components,'material:*'),undefined);
  properties.pop();
  assert.equal(rendererReference(components,'material:*'),'sand');
  assert.equal(rendererReference([],'asset'),undefined);
});

test('an empty named slot uses the common material, explicit assignments take precedence',()=>{
  const slot={key:'material:stone',reference:'material',value:''};
  const source=[{id:'MeshRenderer',properties:[slot,{key:'material:*',reference:'material',value:'copper'}]}];
  assert.equal(rendererReference(source,slot.key),'copper');
  slot.value='basalt';
  assert.equal(rendererReference(source,slot.key),'basalt');
});

import {projectMesh,referenceLocation} from '../src/referenceLogic.ts';
import {readAssetReveal} from '../src/assetNavigation.ts';
test('reference previews and reveal use exact catalog identities, including moved files',()=>{
  const files=[{path:'moved/rock.glb',guid:'abc'},{path:'other/rock.glb',guid:'def'}];
  assert.deepEqual(referenceLocation('abc',files),{target:'asset',path:'moved/rock.glb'});
  assert.deepEqual(referenceLocation('content/other/rock.glb',files),{target:'asset',path:'other/rock.glb'});
  for(const key of ['rock.glb','builtin:cube','../moved/rock.glb','missing/rock.glb',''])
    assert.equal(referenceLocation(key,files),undefined);
});
test('type meshes distinguish the project models folder from content/models',()=>{
  assert.equal(projectMesh('models/sculpt.glb'),'models/sculpt.glb');
  for(const path of ['content/models/sculpt.glb','models/../bad.glb','models/x.txt','builtin:cube'])
    assert.equal(projectMesh(path),undefined);
});
test('material lookup follows the index and preserves inline, missing and inherited identities',()=>{
  const library={library:{stone:{},sand:{}},files:{stone:'content/surfaces/stone~1.material.json'}};
  assert.deepEqual(referenceLocation('stone',[],library),{target:'asset',path:'surfaces/stone~1.material.json'});
  assert.deepEqual(referenceLocation('sand',[],library),{target:'material',path:'sand'});
  for(const name of ['missing','constructor',''])assert.equal(referenceLocation(name,[],library),undefined);
});
test('palette, inspector, folder and project reveal survive deferred panel mounting',()=>{
  assert.deepEqual(readAssetReveal('one/a.png'),{mode:'inspect',path:'one/a.png'});
  for(const mode of ['asset','folder','project']){
    assert.deepEqual(readAssetReveal(mode+'\nmodels/a.glb'),{mode,path:'models/a.glb'});
    assert.equal(readAssetReveal(mode+'\n../bad'),undefined);
  }
  for(const raw of [null,'','unknown\npath','../outside'])assert.equal(readAssetReveal(raw),undefined);
});

import {swatchTexture} from '../src/referenceLogic.ts';
test('material swatches use a single color texture and ignore the normal map',()=>{
  const albedo={op:'sampleTexture',srgb:true,texture:'content/stone.png'};
  const nodes=[albedo,albedo,{op:'sampleTexture',texture:'content/normal.png'}];
  assert.equal(swatchTexture({shaderGraph:{nodes}}),'content/stone.png');
  assert.equal(swatchTexture({texture:'content/iron.png'}),'content/iron.png');
  assert.equal(swatchTexture({texture:'../iron.png'}),null);
  nodes.push({...albedo,texture:'content/cloud.png'});
  assert.equal(swatchTexture({shaderGraph:{nodes}}),undefined);
});

import {createThumbnailCache} from '../src/components/thumbnailCache.ts';
const idle=()=>new Promise(resolve=>setImmediate(resolve));
test('a cold mesh shared by a field and tile handles completion before the pending reply',async()=>{
  let reads=0;
  const cache=createThumbnailCache(async()=>++reads===1?{pending:true}:{url:'rendered'},()=>{});
  cache.load('mesh');cache.load('mesh');cache.finished('mesh');
  await idle();
  assert.equal(cache.url('mesh'),'rendered');
  assert.equal(reads,2);
});
test('a quiet viewport gets one deferred read and stale project replies are dropped',async()=>{
  const timers=[];
  let reads=0;
  const cache=createThumbnailCache(async()=>++reads===1?{pending:true}:{url:'rendered'},()=>{},fn=>timers.push(fn));
  cache.load('mesh');await idle();
  timers.shift()();await idle();
  assert.equal(cache.url('mesh'),'rendered');
  assert.equal(timers.length,0);
  cache.clear();cache.load('mesh');cache.clear();
  await idle();assert.equal(cache.url('mesh'),undefined);
});
test('failed renders do not trigger repeated native requests',async()=>{
  let reads=0;
  const cache=createThumbnailCache(async()=>{reads++;return {pending:true}},()=>{},()=>{});
  cache.load('bad');await idle();
  cache.finished('bad');await idle();
  cache.finished('bad');await idle();
  assert.equal(reads,2);
  assert.equal(cache.url('bad'),undefined);
});
