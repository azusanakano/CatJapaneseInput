import assert from 'node:assert/strict';
import test from 'node:test';

import { extractCaretContext } from '../lib/context.mjs';
import { evaluateCases } from '../lib/evaluate.mjs';
import { candidateFeatures, trainingFeatures } from '../lib/model-features.mjs';
import { loadModel, trainModel } from '../lib/model.mjs';

const dictionarySha256 = 'a'.repeat(64);
const candidates = [
  { id: 0, reading: 'かいとう', value: '回答', consumption: 'full' },
  { id: 1, reading: 'かいとう', value: '解凍', consumption: 'full' },
];

function example(context, intended, mode = 'conversion') {
  return {
    mode,
    context,
    targets: [[intended]],
    segments: [{ reading: 'かいとう', candidates }],
  };
}

function scores(scorer, sample) {
  const segment = sample.segments[0];
  const context = extractCaretContext(sample);
  return segment.candidates.map((candidate, candidateIndex) =>
    scorer({ sample, segment, segmentIndex: 0, candidate, candidateIndex }, context));
}

test('grouped training preserves inference features in candidate order', () => {
  const sample = { ...example('回答を準備する', '回答'), followingContext: '。', visibleContext: ['解凍'] };
  const segment = sample.segments[0];
  const lines = extractCaretContext(sample);
  const candidateIndices = [1, 0];
  const features = trainingFeatures(sample, { segmentIndex: 0, candidateIndices }, lines);
  assert.deepEqual(features, candidateIndices.map(candidateIndex => candidateFeatures({
    sample, segment, segmentIndex: 0, candidate: segment.candidates[candidateIndex], candidateIndex,
  }, lines)));
});

test('an INT8 round trip retains the opposite rankings learned from two lines back', () => {
  const surveys = example('アンケートを書いた。\n明日は作業する。\n', '回答');
  const food = example('冷凍肉を揃えた。\n明日は作業する。\n', '解凍');
  const trained = trainModel([surveys, food], { dictionarySha256, epochs: 800, seed: 9 });
  const saved = JSON.stringify(trained);
  assert(saved.length < 2 * 1024 * 1024);
  const score = loadModel(JSON.parse(saved), { dictionarySha256 });
  const [surveyAnswer, surveyThaw] = scores(score, surveys);
  const [foodAnswer, foodThaw] = scores(score, food);
  assert(surveyAnswer > surveyThaw);
  assert(foodThaw > foodAnswer);
  assert(trained.training.lastEpochLoss < trained.training.firstEpochLoss);
});

test('separate output heads can learn different positives with the same input', () => {
  const conversion = example(null, '回答');
  const prediction = { ...example(null, '解凍', 'prediction'), targets: undefined, acceptedTexts: ['解凍'] };
  const score = loadModel(trainModel([conversion, prediction], { dictionarySha256, epochs: 20, seed: 4 }),
    { dictionarySha256 });
  const [convertedAnswer, convertedThaw] = scores(score, conversion);
  const [predictedAnswer, predictedThaw] = scores(score, prediction);
  assert(convertedAnswer > convertedThaw);
  assert(predictedThaw > predictedAnswer);
});

test('training and evaluation require the same well-formed, nonempty set of labels', () => {
  const sample = { ...example('', '回答', 'prediction'), acceptedTexts: ['回答'] };
  const options = { dictionarySha256, epochs: 1 };
  for (const labels of [
    { targets: null }, { acceptedTexts: null }, { targets: [['回答', '余分']] },
    { acceptedTexts: ['\ud800'] }, { targets: [['\udfff']] },
    { acceptedTexts: [''] }, { targets: [new Array(1)] }, { targets: [], acceptedTexts: [] },
  ]) {
    const rows = [{ ...sample, ...labels }];
    assert.throws(() => trainModel(rows, options), TypeError);
    assert.throws(() => evaluateCases(rows), TypeError);
  }
  const rows = [{ ...sample, targets: [] }, { ...sample, acceptedTexts: undefined }];
  assert.equal(evaluateCases(rows).prediction.baseline.firstCorrect, 2);
  assert.deepEqual(trainModel(rows, options).trainedModes, ['prediction']);
});

test('excludes unaligned and out-of-group positives from training', () => {
  const unaligned = example('', '未知');
  const partial = {
    ...example('', '解凍', 'prediction'),
    segments: [{ reading: 'かいとう', candidates: [candidates[0], { ...candidates[1], consumption: 'partial' }] }],
  };
  assert.throws(() => trainModel([unaligned, partial], { dictionarySha256 }), /positive/i);
});

test('treats all accepted candidates as positive probability mass', () => {
  const sample = { ...example(null, '回答'), targets: [['回答'], ['解凍']] };
  const trained = trainModel([sample], { dictionarySha256, epochs: 1 });
  assert.equal(trained.training.firstEpochLoss, 0);
});

test('model load rejects dictionary mismatches and corrupt quantized payloads', () => {
  const sample = example(null, '回答');
  const options = { dictionarySha256, epochs: 1, seed: 42 };
  const trained = trainModel([sample], options);
  assert.deepEqual(trained, trainModel([sample], options));
  assert.throws(() => loadModel(trained, { dictionarySha256: 'b'.repeat(64) }), /dictionary/i);
  const quantized = trained.parameters.embedding;
  assert.throws(() => loadModel({
    ...trained, parameters: { ...trained.parameters, embedding: { ...quantized, values: 'AA==' } },
  }, { dictionarySha256 }), /embedding/i);
});

test('untrained modes leave candidates tied at the baseline', () => {
  const conversion = example(null, '回答');
  const prediction = example(null, '解凍', 'prediction');
  const score = loadModel(trainModel([conversion], { dictionarySha256 }), { dictionarySha256 });
  assert.deepEqual(scores(score, prediction), [0, 0]);
});

test('the v2 model distinguishes a right-hand sentence or a nearby message with no left text', () => {
  const reply = (value, text, source) => ({
    ...example('', value),
    [source]: source === 'followingContext' ? text : [text],
  });
  const samples = [
    reply('回答', 'をアンケートに書く。', 'followingContext'),
    reply('解凍', 'して冷凍肉を調理する。', 'followingContext'),
    reply('回答', 'アンケートへの回答を記入する。', 'visibleContext'),
    reply('解凍', '冷凍庫から出した肉を解凍する。', 'visibleContext'),
  ];
  const model = trainModel(samples, { dictionarySha256, epochs: 450, seed: 9 });
  assert.equal(model.version, 2);
  const score = loadModel(model, { dictionarySha256 });
  for (const sample of samples) {
    const [answer, thaw] = scores(score, sample);
    assert(sample.targets[0][0] === '回答' ? answer > thaw : thaw > answer);
  }
  const input = { sample: samples[0], segment: samples[0].segments[0],
    segmentIndex: 0, candidate: candidates[0], candidateIndex: 0 };
  assert.equal(score(input, extractCaretContext(samples[0]).slice(0, 5)),
    score(input, extractCaretContext(samples[0])));
});

test('training and scoring include later composition beyond the immediately adjacent segment', () => {
  const composition = (reading, value, intended) => ({
    ...example(null, intended),
    segments: [
      { reading: 'かいとう', candidates },
      { reading: 'して', candidates: [{ id: 0, reading: 'して', value: 'して' }] },
      { reading, candidates: [{ id: 0, reading, value }] },
    ],
    targets: [[intended, 'して', value]],
  });
  const surveys = composition('あんけーとをへんそう', 'アンケートを返送', '回答');
  const food = composition('れいとうにくをちょうり', '冷凍肉を調理', '解凍');
  const model = trainModel([surveys, food], { dictionarySha256, epochs: 800, seed: 9 });
  assert.equal(model.version, 2);
  const score = loadModel(model, { dictionarySha256 });

  for (const [sample, intendedIndex] of [[surveys, 0], [food, 1]]) {
    const segmentIndex = 0;
    const segment = sample.segments[segmentIndex];
    const values = candidates.map((candidate, candidateIndex) =>
      score({ sample, segment, segmentIndex, candidate, candidateIndex }));
    assert(values[intendedIndex] - values[1 - intendedIndex] > 0.15);
  }
});
