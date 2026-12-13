import test from 'node:test';
import assert from 'node:assert/strict';
import { CLOUD_PLATFORMS, canStart, formatSeconds, minutesNote, nextStep, parsePlatforms, signingNotes, stateTone } from '../src/panels/cloudBuildLogic.ts';

const ready = {gh:{path:'gh',version:'2.89.0'},login:'octo',git:{git:true,repository:'octo/g',branch:'main',unpushedCommits:0,workflowLocal:true},
  repository:{name:'octo/g',private:true,defaultBranch:'main',url:'u',actionsMinutesNote:''},workflowOnDefaultBranch:true,problems:[],ready:true,
  signing:{android:{signed:false,missing:['ANDROID_KEYSTORE_BASE64'],withoutSecrets:'debug key'},ios:{signed:true,missing:[],withoutSecrets:'sim'},
    macos:{signed:true,missing:[],withoutSecrets:'adhoc',notarized:false},windows:{signed:false,missing:['W'],withoutSecrets:'unsigned'}}};

test('setup walks gh -> sign-in -> repository -> workflow -> push -> unpushed -> ready', () => {
  assert.equal(nextStep(null), 'install-gh');
  assert.equal(nextStep({...ready, gh:null}), 'install-gh');
  assert.equal(nextStep({...ready, login:null}), 'login');
  assert.equal(nextStep({...ready, repository:null}), 'repository');
  assert.equal(nextStep({...ready, workflowOnDefaultBranch:false, git:{...ready.git, workflowLocal:false}}), 'workflow');
  assert.equal(nextStep({...ready, workflowOnDefaultBranch:false}), 'push');
  assert.equal(nextStep({...ready, git:{...ready.git, unpushedCommits:2}}), 'unpushed');
  assert.equal(nextStep(ready), 'ready');
});

test('start needs a ready repository, a platform and Release for protection', () => {
  assert.equal(canStart(ready, ['web'], 'Release', false), null);
  assert.match(canStart(ready, [], 'Release', false), /at least one/);
  assert.match(canStart(ready, ['web'], 'Debug', true), /Release-only/);
  assert.match(canStart({...ready, login:null}, ['web'], 'Release', false), /Sign in/);
});

test('signing notes skip linux/web and explain unsigned output', () => {
  const n = signingNotes(ready.signing, ['linux', 'android', 'macos', 'web']);
  assert.deepEqual(n.map(x => x.platform), ['android', 'macos']);
  assert.equal(n[0].text, 'debug key');
  assert.match(n[1].text, /not notarized/);
});

test('minutes note: free on public, multipliers on private', () => {
  assert.match(minutesNote({...ready, repository:{...ready.repository, private:false}}, ['ios']), /free/);
  assert.match(minutesNote(ready, ['ios', 'windows']), /×10.*×2/);
  assert.equal(minutesNote(null, ['web']), '');
});

test('helpers', () => {
  assert.deepEqual(parsePlatforms('all'), [...CLOUD_PLATFORMS]);
  assert.deepEqual(parsePlatforms(['web', 'IOS', 'psp']), ['ios', 'web']);
  assert.equal(formatSeconds(125), '2 min 5 s');
  assert.equal(formatSeconds(45), '45 s');
  assert.equal(stateTone('failure'), 'danger');
});
