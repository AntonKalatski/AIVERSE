import test from 'node:test';
import assert from 'node:assert/strict';
import { answerPluginOp, pluginOpOwner, registerPluginOp, runPluginOp } from '../src/pluginOps.ts';

test('only declared, unclaimed names register; dispose frees the name', async () => {
  assert.throws(() => registerPluginOp('sim-kit', ['sim_kit_run'], 'sim_kit_other', () => 1), /Declare sim_kit_other/);
  const d = registerPluginOp('sim-kit', ['sim_kit_run'], 'sim_kit_run', args => ({ doubled: args.n * 2 }));
  assert.throws(() => registerPluginOp('sim-kit', ['sim_kit_run'], 'sim_kit_run', () => 1), /already registered/);
  assert.equal(pluginOpOwner('sim_kit_run'), 'sim-kit');
  assert.deepEqual(await runPluginOp('sim_kit_run', { n: 21 }), { doubled: 42 });
  d.dispose();
  assert.equal(pluginOpOwner('sim_kit_run'), undefined);
  await assert.rejects(runPluginOp('sim_kit_run', {}), /not running/);
});

test('a slow or failing handler becomes an error', async () => {
  const slow = registerPluginOp('p', ['p_slow'], 'p_slow', () => new Promise(() => {}));
  await assert.rejects(runPluginOp('p_slow', {}, 20), /did not finish in time/);
  slow.dispose();
  const bad = registerPluginOp('p', ['p_bad'], 'p_bad', () => { throw new Error('boom'); });
  await assert.rejects(runPluginOp('p_bad', {}), /boom/);
  bad.dispose();
});

test('a page answers a native call only for its own running plugin, after winning the claim', async () => {
  const replies = [];
  const bridge = granted => ({ claim: async () => granted, reply: async (ticket, outcome) => { replies.push([ticket, outcome]); } });
  const d = registerPluginOp('sim-kit', ['sim_kit_run', 'sim_kit_fail'], 'sim_kit_run', args => ({ steps: args.steps, f: () => 1 }));
  const f = registerPluginOp('sim-kit', ['sim_kit_run', 'sim_kit_fail'], 'sim_kit_fail', () => { throw new Error('no data'); });
  assert.equal(await answerPluginOp({ ticket: 't0', plugin: 'other', op: 'sim_kit_run', args: {} }, bridge(true)), 'skipped');
  assert.equal(await answerPluginOp({ ticket: 't1', plugin: 'sim-kit', op: 'nope', args: {} }, bridge(true)), 'skipped');
  assert.equal(await answerPluginOp({ ticket: 't2', plugin: 'sim-kit', op: 'sim_kit_run', args: {} }, bridge(false)), 'lost');
  assert.equal(await answerPluginOp({ ticket: 't3', plugin: 'sim-kit', op: 'sim_kit_run', args: { steps: 5 } }, bridge(true)), 'done');
  assert.equal(await answerPluginOp({ ticket: 't4', plugin: 'sim-kit', op: 'sim_kit_fail' }, bridge(true)), 'done');
  assert.deepEqual(replies, [['t3', { result: { steps: 5 } }], ['t4', { error: 'no data' }]]);
  d.dispose(); f.dispose();
});
