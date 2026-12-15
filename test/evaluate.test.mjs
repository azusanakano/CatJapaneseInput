import assert from 'node:assert/strict';
import { test } from 'node:test';
import { evaluateCases } from '../lib/evaluate.mjs';

function segment(reading, ...values) {
  return {
    reading,
    candidates: values.map((value, id) => ({ id, value, reading, consumption: 'full' })),
  };
}

test('T17 counts one fewer selection key when the target moves to the top', () => {
  const result = evaluateCases([{
    mode: 'conversion',
    segments: [segment('はし', '橋', '箸')],
    targets: [['箸']],
    context: '箸を用意した。',
  }]);
  assert.equal(result.conversion.baseline.totalOperations, 2);
  assert.equal(result.conversion.currentLine.totalOperations, 1);
  assert.equal(result.conversion.threeLines.firstCorrect, 1);
  assert.equal(result.conversion.oracle.firstCorrect, 1);
});

test('older lines can change a prediction while the current line stays fixed', () => {
  const result = evaluateCases([{
    mode: 'prediction',
    segments: [{
      reading: 'かいと',
      candidates: segment('かいとう', '回答', '解凍').candidates,
    }],
    acceptedTexts: ['解凍'],
    context: '解凍する肉を用意した。\n作業は明日進める。\n',
  }]);
  assert.equal(result.prediction.baseline.firstCorrect, 0);
  assert.equal(result.prediction.baseline.topThreeCorrect, 1);
  assert.equal(result.prediction.currentLine.firstCorrect, 0);
  assert.equal(result.prediction.threeLines.firstCorrect, 1);
});

test('oracle keeps the one-promotion limit and respects correlated alternatives', () => {
  const result = evaluateCases([
    {
      mode: 'conversion',
      segments: [segment('きかい', '機会', '機械'), segment('たいしょう', '大将', '対象')],
      targets: [['機械', '対象']],
    },
    {
      mode: 'conversion',
      segments: [segment('きかい', '機会', '機械'), segment('たいしょう', '大将', '対象')],
      targets: [['機会', '対象'], ['機械', '大将']],
    },
  ]);
  assert.equal(result.conversion.allCandidateReachable, 2);
  assert.equal(result.conversion.baseline.firstCorrect, 0);
  assert.equal(result.conversion.oracle.firstCorrect, 1);
  assert.equal(result.conversion.oracle.totalOperations, 3);
});

test('a missing candidate stays in the denominator and uses the operation cap', () => {
  const result = evaluateCases([
    {
      mode: 'prediction',
      segments: [segment('かき')],
      acceptedTexts: ['柿'],
    },
    {
      mode: 'prediction',
      segments: [segment('かき', '牡蠣', '書き', '掻き', '柿')],
      acceptedTexts: ['柿'],
    },
  ], { operationLimit: 3 });
  assert.equal(result.prediction.cases, 2);
  assert.equal(result.prediction.allCandidateReachable, 1);
  assert.equal(result.prediction.baseline.completed, 0);
  assert.equal(result.prediction.baseline.totalOperations, 6);
  assert.equal(result.prediction.oracle.completed, 1);
});

test('an already-correct baseline is used when the first accepted alternative needs keys', () => {
  const result = evaluateCases([{
    mode: 'conversion',
    segments: [segment('はし', '橋', '箸')],
    targets: [['箸'], ['橋']],
  }]);
  assert.equal(result.conversion.baseline.totalOperations, 1);
});

test('full-text evaluation can find a path without inventing aligned gold labels', () => {
  const result = evaluateCases([{
    mode: 'conversion',
    segments: [segment('はし', '橋', '箸'), segment('おる', '折る')],
    acceptedTexts: ['箸折る'],
  }]);
  assert.equal(result.conversion.allCandidateReachable, 1);
  assert.equal(result.conversion.baseline.totalOperations, 2);
  assert.equal(result.conversion.scoringGroupsWithGold, 0);
});

test('a two-segment head is displayed and committed once, even if the covered list is empty', () => {
  const first = segment('とうきょう', '東京大学');
  Object.assign(first.candidates[0], { reading: 'とうきょうだいがく', convertedSegmentCount: 2 });
  for (const second of [segment('だいがく', '大学'), segment('だいがく')]) {
    const sample = { mode: 'conversion', segments: [first, second] };
    const { conversion } = evaluateCases([{ ...sample, acceptedTexts: ['東京大学'] }]);
    assert.equal(conversion.baseline.firstCorrect, 1);
    assert.equal(conversion.baseline.totalOperations, 1);
    assert.equal(conversion.allCandidateReachable, 1);
    assert.equal(conversion.displayedTargetReachable, 1);
    const doubled = evaluateCases([{ ...sample, acceptedTexts: ['東京大学大学'] }]);
    assert.equal(doubled.conversion.displayedTargetReachable, 0);
  }
});

test('Right moves one logical segment after selecting a spanning candidate', () => {
  const first = segment('とうきょう', '東京', '東京大学');
  first.candidates[1].convertedSegmentCount = 2;
  const sample = {
    mode: 'conversion', segments: [first, segment('だいがく'), segment('こう', '公', '校')],
    acceptedTexts: ['東京大学校'],
  };
  const { conversion } = evaluateCases([sample]);
  assert.equal(conversion.baseline.firstCorrect, 0);
  assert.equal(conversion.baseline.totalOperations, 4); // Down, Right, Down, Enter
  assert.equal(conversion.oracle.totalOperations, 2);
  for (const fields of [{ consumption: 'partial' }, { attributes: ['COMMAND_CANDIDATE'] }]) {
    const blocked = structuredClone(sample);
    Object.assign(blocked.segments[0].candidates[1], fields);
    const result = evaluateCases([blocked]).conversion;
    assert.equal(result.displayedTargetReachable, 1);
    assert.equal(result.allCandidateReachable, 0);
  }
});

test('minimum operation counts agree with enumerating split and spanning choices', () => {
  const segments = [segment('あ', 'AB', 'A', 'ABC'), segment('い', 'Y', 'BX'), segment('う', 'C', 'X')];
  segments[0].candidates[0].convertedSegmentCount = 2;
  segments[0].candidates[1].convertedSegmentCount = 0;
  segments[0].candidates[2].convertedSegmentCount = 3;
  segments[1].candidates[1].convertedSegmentCount = 2;

  // Walk forward and count Right keys up to the last non-head choice.
  const costs = new Map();
  function enumerate(index, text, depth, downs, rights) {
    if (index === segments.length) {
      costs.set(text, Math.min(costs.get(text) ?? Infinity, downs + rights + 1));
      return;
    }
    for (const [rank, candidate] of segments[index].candidates.entries()) {
      enumerate(index + (candidate.convertedSegmentCount || 1), text + candidate.value,
        depth + 1, downs + rank, rank ? depth : rights);
    }
  }
  enumerate(0, '', 0, 0, 0);
  for (const [text, cost] of costs) {
    const { conversion } = evaluateCases([{ mode: 'conversion', segments, acceptedTexts: [text] }]);
    assert.equal(conversion.baseline.totalOperations, cost, text);
    assert.equal(conversion.baseline.firstCorrect, Number(cost === 1), text);
  }
});

test('a spanning choice cannot silently replace a fixed segment', () => {
  const first = segment('あ', 'AB', 'A');
  first.candidates[0].convertedSegmentCount = 2;
  const segments = [first, { ...segment('い', 'Y'), fixed: true }];
  const { conversion } = evaluateCases([{ mode: 'conversion', segments, acceptedTexts: ['AB'] }]);
  assert.equal(conversion.displayedTargetReachable, 1);
  assert.equal(conversion.allCandidateReachable, 0);
  const split = evaluateCases([{ mode: 'conversion', segments, acceptedTexts: ['AY'] }]);
  assert.equal(split.conversion.baseline.totalOperations, 2);
});

test('evaluates the same model with older slots masked and rejects dictionary drift', () => {
  const sample = {
    mode: 'conversion',
    segments: [segment('はし', '橋', '箸')],
    targets: [['箸']],
    context: '箸\n\n',
    provenance: { dictionarySha256: 'a'.repeat(64) },
  };
  const model = {
    dictionarySha256: 'a'.repeat(64),
    score: ({ candidate }, lines) => Number(lines[0].text === candidate.value),
  };
  const result = evaluateCases([sample], { model });
  assert.equal(result.conversion.modelCurrentLine.firstCorrect, 0);
  assert.equal(result.conversion.modelThreeLines.firstCorrect, 1);
  assert.throws(() => evaluateCases([{ ...sample, provenance: undefined }], { model }),
    /dictionary/u);
});

test('counts an empty reply as a baseline result when visible context is disabled or unsupported', () => {
  const dictionarySha256 = 'a'.repeat(64);
  const sample = {
    mode: 'conversion', context: '', followingContext: '',
    visibleContext: ['食卓に箸を並べてください。'],
    segments: [segment('はし', '橋', '箸')],
    targets: [['箸']], provenance: { dictionarySha256 },
  };
  const model = {
    dictionarySha256, contextLineCount: 7,
    score: ({ candidate }) => Number(candidate.value === '箸'),
  };
  let result = evaluateCases([sample], { model });
  assert.equal(result.conversion.modelFieldContext.firstCorrect, 0);
  assert.equal(result.conversion.modelVisibleContext.firstCorrect, 1);
  result = evaluateCases([sample], { model: { ...model, contextLineCount: 3 } });
  assert.equal(result.conversion.modelVisibleContext.firstCorrect, 0);
});

test('evaluates an in-progress sentence when document context is unavailable', () => {
  const dictionarySha256 = 'a'.repeat(64);
  const sample = {
    mode: 'conversion', context: null,
    segments: [segment('ゆうしょくで', '夕食で'), segment('はし', '橋', '箸')],
    targets: [['夕食で', '箸']], provenance: { dictionarySha256 },
  };
  const model = {
    dictionarySha256, contextLineCount: 3,
    score: ({ candidate }) => Number(candidate.value === '箸'),
  };
  const result = evaluateCases([sample], { model });
  assert.equal(result.conversion.baseline.firstCorrect, 0);
  assert.equal(result.conversion.modelThreeLines.firstCorrect, 1);

  const following = {
    ...sample,
    segments: [segment('はし', '橋', '箸'), segment('でたべる', 'で食べる')],
    targets: [['箸', 'で食べる']],
  };
  assert.equal(evaluateCases([following], {
    model: { ...model, contextLineCount: 7 },
  }).conversion.modelThreeLines.firstCorrect, 1);
  assert.equal(evaluateCases([following], { model }).conversion.modelThreeLines.firstCorrect, 0);
});

test('a partial prediction remains a displayed match but does not complete the target', () => {
  const result = evaluateCases([{
    mode: 'prediction',
    segments: [{ reading: 'かき', candidates: [
      { id: 0, value: '柿', reading: 'か', consumption: 'partial' },
      { id: 1, value: '牡蠣', reading: 'かき', consumption: 'full' },
    ] }],
    targets: [['柿']],
  }]);
  assert.equal(result.prediction.displayedTargetReachable, 1);
  assert.equal(result.prediction.allCandidateReachable, 0);
  assert.equal(result.prediction.baseline.firstCorrect, 0);
  assert.equal(result.prediction.baseline.completed, 0);
});

test('counted operations cannot replace a fixed segment or select command output as text', () => {
  const fixed = { ...segment('はし', '橋', '箸'), fixed: true };
  const command = {
    reading: 'よみ',
    candidates: [{ id: 0, value: '読み', reading: 'よみ', attributes: ['COMMAND_CANDIDATE'] }],
  };
  const result = evaluateCases([
    { mode: 'conversion', segments: [fixed], targets: [['箸']] },
    { mode: 'conversion', segments: [command], targets: [['読み']] },
  ]);
  assert.equal(result.conversion.displayedTargetReachable, 2);
  assert.equal(result.conversion.allCandidateReachable, 0);
  assert.equal(result.conversion.baseline.completed, 0);
});
