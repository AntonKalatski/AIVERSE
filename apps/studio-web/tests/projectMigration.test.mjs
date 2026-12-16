import test from 'node:test';
import assert from 'node:assert/strict';
import { migrationRequest } from '../src/projectMigration.ts';

const scope = {expectedProject:'games/fixture', expectedLifetime:'12'};
const preview = {fromFormat:1,toFormat:2,dryRun:true,applied:false,errors:[],ticket:'7',
  changes:[{file:'game.json',what:'replacements'}]};
test('migration submits only a confirmed native review for this workspace', () => {
  assert.deepEqual(migrationRequest(scope,preview,true,false),{...scope,ticket:'7',confirmed:true});
  assert.equal(migrationRequest(scope,preview,false,false),null);
  assert.equal(migrationRequest(scope,preview,true,true),null);
  assert.equal(migrationRequest({...scope,expectedLifetime:''},preview,true,false),null);
});
test('migration rejects absent, failed, applied or stale previews', () => {
  assert.equal(migrationRequest(scope,null,true,false),null);
  for (const change of [{errors:['conflict']},{ticket:''},{applied:true},{dryRun:false},{fromFormat:2},{fromFormat:3}])
    assert.equal(migrationRequest(scope,{...preview,...change},true,false),null);
});
