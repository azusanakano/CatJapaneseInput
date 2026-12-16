import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { mkdtemp, rm, writeFile } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { dirname, join, resolve } from 'node:path';
import { test } from 'node:test';
import { fileURLToPath } from 'node:url';
import { evaluateCases } from '../lib/evaluate.mjs';
import { trainModel, loadModel } from '../lib/model.mjs';
import { productContext } from '../lib/product.mjs';

const dictionarySha256 = 'a'.repeat(64);
const sample = {
  mode: 'prediction', context: '肉を解凍します。', followingContext: '解凍', visibleContext: ['解凍'],
  segments: [{ reading: 'かいとう', candidates: [
    { id: 0, value: '回答', reading: 'かいとう', consumption: 'full' },
    { id: 1, value: '解凍', reading: 'かいとう', consumption: 'full' },
  ] }],
  targets: [['解凍']], provenance: { dictionarySha256 },
};

function evaluate(row, score) {
  const model = score && { dictionarySha256, score };
  return evaluateCases([row], { model, product: true })[row.mode];
}

test('product predictions ignore all live text and preserve baseline without confirmed history', () => {
  const score = ({ candidateIndex }) => candidateIndex;
  for (const inputHistory of [undefined, '', '\r\n\u0085\u2028']) {
    const result = evaluate({ ...sample, inputHistory }, score);
    assert.equal(result.modelVisibleContext.firstCorrect, 1);
    assert.deepEqual(result.product, result.baseline);
  }
});

test('product model uses strict 0.15 margins and a 0.25 history match bonus', () => {
  const score = value => ({ candidateIndex }) => candidateIndex * value;
  const neutral = { ...sample, inputHistory: '本文' };
  assert.equal(evaluate(neutral, score(0.15)).product.promoted, 0);
  assert.equal(evaluate(neutral, score(0.16)).product.promoted, 1);
  const match = { ...sample, inputHistory: '解凍' };
  assert.equal(evaluate(match, score(-0.11)).product.promoted, 0);
  assert.equal(evaluate(match, score(-0.09)).product.promoted, 1);
});

test('product recurrence fallback keeps the newest 32 KiB on a UTF-8 boundary', () => {
  const retained = '解凍' + 'x'.repeat(32768 - 6);
  assert.equal(evaluate({ ...sample, inputHistory: '回答' + retained }).product.firstCorrect, 1);
  assert.equal(evaluate({ ...sample, inputHistory: retained + 'x' }).product.firstCorrect, 0);
  const { history } = productContext({ ...sample, inputHistory: '😀' + retained + 'x' }, 3)(0);
  assert.equal(history, retained.slice(1) + 'x');
  assert.throws(() => evaluate({ ...sample, inputHistory: '\ud800' }), /history/i);
});

test('history declines excessive mark runs before NFC without changing ordinary text', () => {
  const read = inputHistory => productContext({ ...sample, inputHistory }, 3)(0).history;
  const marks = '\u0315\u0300'.repeat(32);
  const text = 'か\u3099字' + marks + '字' + marks;
  assert.equal(read(text), text.normalize('NFC'));
  assert.equal(read(marks + '\u3099'), '');
  assert.equal(read(marks.repeat(256)), '');
  const expanded = '\u0344'.repeat(32);
  assert.equal(read('x' + expanded), ('x' + expanded).normalize('NFC'));
  assert.equal(read('é' + expanded), ''); // One more mark from the starter.
  assert.equal(read(('x' + expanded + '\u0f73'.repeat(32)).repeat(203)), '');
  const multilingual = 'か\u3099é\u0327한글\u09c7\u09be\u0f73';
  assert.equal(read(multilingual), multilingual.normalize('NFC'));
});

test('product conversion prefers live and neighboring composition text before history', () => {
  const conversion = { ...sample, mode: 'conversion', context: null, followingContext: null,
    visibleContext: [], inputHistory: '解凍' };
  const score = ({ candidate }, lines) => Number(lines.some(line => line.text.includes(candidate.value)));
  assert.equal(evaluate(conversion, score).product.firstCorrect, 1);
  assert.equal(evaluate({ ...conversion, context: '回答' }, score).product.firstCorrect, 0);
  const prefix = { reading: 'かいとう', candidates: [{ id: 0, value: '回答', reading: 'かいとう' }] };
  const sentence = { ...conversion, segments: [prefix, ...conversion.segments], targets: [['回答', '解凍']] };
  assert.equal(evaluate(sentence, score).product.firstCorrect, 0);
  assert.equal(evaluate(conversion).product.firstCorrect, 1);
  assert.equal(evaluate({ ...conversion, context: '回答' }).product.firstCorrect, 0);
  const v1 = { dictionarySha256, score, contextLineCount: 3 };
  const onlyRight = { ...conversion, followingContext: '本文' };
  const result = evaluateCases([onlyRight], { product: true, model: v1 });
  assert.equal(result.conversion.product.firstCorrect, 0);
});

test('explicit prediction history is used in training even with different live context', () => {
  const train = input => trainModel([input], { dictionarySha256, epochs: 1 });
  const record = { ...sample, inputHistory: '回答\n解凍' };
  const elsewhere = { ...record, context: null, followingContext: null, visibleContext: [] };
  const left = train(record);
  const right = train(elsewhere);
  assert.equal(left.version, right.version);
  assert.equal(left.training.firstEpochLoss, right.training.firstEpochLoss);
  assert.throws(() => train({ ...record, inputHistory: '' }), /positive/i);
});

test('untrained prediction uses recurrence alone, including on a loaded model', () => {
  const raw = trainModel([{ ...sample, mode: 'conversion' }], { dictionarySha256, epochs: 1 });
  const score = loadModel(raw, { dictionarySha256 });
  const result = evaluate({ ...sample, inputHistory: '解凍' }, score);
  assert.equal(result.modelVisibleContext.firstCorrect, 0);
  assert.equal(result.product.firstCorrect, 1);
});

test('product model pools older lines without joining n-grams across breaks', () => {
  const raw = trainModel([sample], { dictionarySha256, epochs: 1, seed: 9 });
  const score = loadModel(raw, { dictionarySha256 });
  const prepare = inputHistory => productContext({ ...sample, inputHistory }, 7)(0).lines;
  const segment = sample.segments[0];
  const input = { sample, segment, segmentIndex: 0, candidateIndex: 0, candidate: segment.candidates[0] };
  assert.equal(score(input, prepare('回答\r\n' + '\n'.repeat(8192))), score(input, prepare('回答\n回答\n')));
  const pooled = prepare('回\u0085答\u2028\n\n');
  assert.equal(pooled[0].grams.length, 2); // Two unigrams. No bigram for 回答.
  assert.deepEqual(pooled[0].grams, pooled[1].grams);
  assert.equal(pooled[2].grams.length, 0);
  const short = prepare('か\u3099\r\n');
  assert.deepEqual(short.map(line => line.state), [
    'unavailable', 'text', 'empty', 'unavailable', 'unavailable', 'unavailable', 'unavailable',
  ]);
  assert.equal(short[1].text, 'が');
});

test('evaluate --product reports the original prediction order for a fixture without input history', () => {
  const cli = fileURLToPath(new URL('../tools/evaluate.mjs', import.meta.url));
  const data = fileURLToPath(new URL('fixtures/candidates.jsonl', import.meta.url));
  const output = execFileSync(process.execPath, [cli, data, '--product'], { encoding: 'utf8', windowsHide: true });
  const { prediction } = JSON.parse(output);
  assert.equal(prediction.product.firstCorrect, 1);
  assert.equal(prediction.threeLines.firstCorrect, 2);
});

test('train and evaluate CLIs share explicit history independently of diagnostic margins', async t => {
  const parent = resolve(tmpdir());
  const dir = await mkdtemp(join(parent, 'catj-product-'));
  assert.equal(dirname(resolve(dir)), parent);
  t.after(() => rm(dir, { recursive: true, force: true, maxRetries: 2 }));
  const data = join(dir, 'cases.jsonl');
  const model = join(dir, 'model.json');
  const record = { ...sample, inputHistory: '解凍', context: '回答', visibleContext: ['回答'] };
  await writeFile(data, JSON.stringify(record) + '\n', { flag: 'wx' });
  const run = (tool, args) => execFileSync(process.execPath, [
    fileURLToPath(new URL('../tools/' + tool + '.mjs', import.meta.url)), data, ...args,
  ], { encoding: 'utf8', windowsHide: true });
  run('train', [model, '--epochs', '8']);
  const args = ['--model', model, '--prediction-min-lead', '999'];
  const diagnostic = JSON.parse(run('evaluate', args));
  const combined = JSON.parse(run('evaluate', [...args, '--product']));
  assert.equal(combined.prediction.product.firstCorrect, 1);
  assert.equal(combined.prediction.modelThreeLines.firstCorrect, 0);
  delete combined.prediction.product;
  delete combined.conversion.product;
  assert.deepEqual(combined, diagnostic);
});
