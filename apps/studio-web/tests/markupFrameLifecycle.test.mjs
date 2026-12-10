import test from 'node:test';
import assert from 'node:assert/strict';
import {MarkupPollFence,markupFrameKey} from '../src/panels/markupFrameLifecycle.ts';

test('same serial in a new epoch is not the same captured frame',()=>{
  assert.equal(markupFrameKey({epoch:'1',serial:'8'}),markupFrameKey({epoch:'1',serial:'8'}));
  assert.notEqual(markupFrameKey({epoch:'1',serial:'8'}),markupFrameKey({epoch:'2',serial:'8'}));
  assert.notEqual(markupFrameKey({epoch:'1',serial:'8'}),markupFrameKey({epoch:'1',serial:'9'}));
  assert.equal(markupFrameKey(null),null);
  assert.equal(markupFrameKey({epoch:'1'}),null);
  assert.equal(markupFrameKey({serial:'8'}),null);
});
test('a late status or frame reply cannot overwrite a completed foreground operation',async()=>{
  const fence=new MarkupPollFence(),applied=[];
  let finish;
  const response=new Promise(resolve=>{finish=resolve;});
  const old=fence.token();
  const poll=response.then(value=>{if(fence.accepts(old))applied.push(value);});
  fence.invalidate(); // preview/accept/rollback/history action begins
  applied.push('foreground result');
  finish('stale status');await poll;
  assert.deepEqual(applied,['foreground result']);
  const next=fence.token();
  assert.equal(fence.accepts(next),true);
  fence.invalidate();
  assert.equal(fence.accepts(next),false);
  assert.equal(fence.accepts(fence.token()),true);
});
