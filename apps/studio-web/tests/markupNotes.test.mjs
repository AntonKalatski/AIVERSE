import test from 'node:test';
import assert from 'node:assert/strict';
import {MARKUP_NOTE_MAX_BYTES,markupNoteValid,markupHasInstruction,markupBadgePoint,markupWireStrokes} from '../src/panels/markupNotes.ts';
test('note validation mirrors the native limit and control-byte rule',()=>{
  assert.equal(markupNoteValid('Move the tower'),true);
  assert.equal(markupNoteValid('x'.repeat(MARKUP_NOTE_MAX_BYTES)),true);
  assert.equal(markupNoteValid('x'.repeat(MARKUP_NOTE_MAX_BYTES+1)),false);
  assert.equal(markupNoteValid('я'.repeat(257)),false); // 514 UTF-8 bytes
  assert.equal(markupNoteValid('a\nb'),false);
  assert.equal(markupNoteValid('a\u007fb'),false);
});
test('a note alone is enough, blanks are not',()=>{
  assert.equal(markupHasInstruction([{note:''},{}],''),false);
  assert.equal(markupHasInstruction([{note:'  \t'}],' '),false);
  assert.equal(markupHasInstruction([{note:'spawn units'}],''),true);
  assert.equal(markupHasInstruction([],'check this'),true);
});
test('badge sits at the top-left of the mark bounds',()=>{
  assert.deepEqual(markupBadgePoint([[.6,.4],[.2,.9]]),[.2,.4]);
  assert.deepEqual(markupBadgePoint([]),[0,0]);
});
test('blank notes are dropped from the wire payload',()=>{
  const p=[[0,0],[1,1]];
  assert.deepEqual(markupWireStrokes([{tool:'arrow',points:p,note:' '},{tool:'pen',points:p,note:'here'},{tool:'ellipse',points:p}]),
    [{tool:'arrow',points:p},{tool:'pen',points:p,note:'here'},{tool:'ellipse',points:p}]);
});
