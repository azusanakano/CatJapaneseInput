import assert from 'node:assert/strict';
import { execFileSync, spawnSync } from 'node:child_process';
import { mkdtemp, readFile, rm, writeFile } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { dirname, join, resolve } from 'node:path';
import test from 'node:test';

import { extractCaretContext, extractContext } from '../../lib/context.mjs';
import { loadModel, trainModel } from '../../lib/model.mjs';
import { productScoring } from '../../lib/product.mjs';
import { exportNativeModel } from './export-model.mjs';

const dictionarySha256 = 'a'.repeat(64);
const candidates = [
  { id: 0, reading: 'カイﾄｳ', value: '回答', cost: 1_200, consumption: 'full' },
  { id: 1, reading: 'かいとう', value: '解凍', cost: 1_250, consumption: 'full' },
];
const samples = ['conversion', 'prediction'].flatMap(mode => [
  { mode, context: 'アンケートへの回答を集めます。\n作業は明日進めます。\n', targets: [['回答']] },
  { mode, context: '肉を解凍します。\n作業は明日進めます。\n', targets: [['解凍']] },
]).map(sample => ({ ...sample, segments: [{ reading: 'かいとう', candidates }] }));
const data = trainModel(samples, { dictionarySha256, epochs: 300, seed: 9 });

test('the native export stores both trained heads and exact signed INT8 bytes', () => {
  const binary = exportNativeModel(data);
  assert.equal(binary.length, 1_072_752);
  assert.equal(binary.toString('ascii', 0, 8), 'CATJINT8');
  assert.equal(binary.readUInt32LE(8), 1);
  assert.equal(binary.readUInt32LE(12), 0x00110000);
  assert.equal(binary.toString('ascii', 16, 80), dictionarySha256);
  assert.equal(binary[80], 3);
  const order = ['embedding', 'firstWeights', 'firstBias', 'secondWeights', 'secondBias', 'conversion', 'prediction'];
  let offset = 144;
  for (const [index, name] of order.entries()) {
    const { scale, values } = data.parameters[name];
    assert.equal(binary.readDoubleLE(88 + 8 * index), scale, name);
    const bytes = Buffer.from(values, 'base64');
    assert.ok(binary.subarray(offset, offset + bytes.length).equals(bytes), name);
    offset += bytes.length;
  }
  assert.equal(offset, binary.length);
  const reversed = Object.fromEntries(Object.entries(data.parameters).reverse());
  assert.ok(exportNativeModel({ ...data, parameters: reversed }).equals(binary));
});

test('the native export rejects a malformed quantized parameter', () => {
  const malformed = structuredClone(data);
  malformed.parameters.firstBias.scale = 0;
  assert.throws(() => exportNativeModel(malformed), /firstBias/);
});

test('model CLIs agree on the byte limit and do not print malformed input', async t => {
  const dir = await mkdtemp(join(tmpdir(), 'catj-model-cli-'));
  t.after(() => rm(dir, { recursive: true, force: true, maxRetries: 2 }));
  const input = join(dir, 'model.json');
  const output = join(dir, 'model.bin');
  const cases = join(dir, 'cases.jsonl');
  await writeFile(cases, JSON.stringify({ ...samples[0], provenance: { dictionarySha256 } }));
  const run = (...args) => spawnSync(process.execPath, args,
    { cwd: import.meta.dirname, encoding: 'utf8', windowsHide: true });
  const exportModel = () => run('export-model.mjs', input, output);
  const evaluate = () => run('../evaluate.mjs', cases, '--model', input);
  const limit = 2 * 1024 ** 2;
  const json = JSON.stringify(data);
  const full = json + ' '.repeat(limit - Buffer.byteLength(json));
  await writeFile(input, full);
  for (const command of [evaluate, exportModel]) {
    const result = command();
    assert.equal(result.status, 0, result.stderr);
  }
  assert.match(exportModel().stderr, /EEXIST/);
  assert.ok((await readFile(output)).equals(exportNativeModel(data)));
  await rm(output);
  for (const [description, bytes, message] of [
    ['one byte over the limit', full + ' ', /exceeds 2 MiB/],
    ['malformed JSON', 'PRIVATE_MARKER', /valid UTF-8 JSON/],
    ['invalid UTF-8', Buffer.from([0xff]), /valid UTF-8 JSON/],
  ]) {
    await t.test(description, async () => {
      await writeFile(input, bytes);
      for (const command of [evaluate, exportModel]) {
        const result = command();
        assert.equal(result.status, 1);
        assert.doesNotMatch(result.stdout + result.stderr, /PRIVATE_MARKER/);
        assert.match(result.stderr, message);
      }
      await assert.rejects(readFile(output), { code: 'ENOENT' });
    });
  }
});

const nativeProbe = process.env.CATJ_NATIVE_MODEL_TEST;
test('the native model validates the blob and matches JS INT8 scores for both contexts and heads', {
  skip: !nativeProbe && 'set CATJ_NATIVE_MODEL_TEST to the compiled native model test',
}, async t => {
  const parent = resolve(tmpdir());
  const dir = await mkdtemp(join(parent, 'catj-int8-test-'));
  assert.equal(dirname(resolve(dir)), parent);
  t.after(() => rm(dir, { recursive: true, force: true, maxRetries: 2 }));
  const caretSamples = samples.map(sample => ({
    ...sample, followingContext: 'かたちを整える。', visibleContext: [sample.context.split('\n')[0]],
  }));
  const caretModel = trainModel(caretSamples, { dictionarySha256, epochs: 300, seed: 9 });
  for (const [model, fixtures] of [[data, samples], [caretModel, caretSamples]]) {
    const binary = join(dir, `context-v${model.version}.bin`);
    await writeFile(binary, exportNativeModel(model), { flag: 'wx' });
    const score = loadModel(model, { dictionarySha256 });
    const expected = fixtures.flatMap((sample) => {
      const segment = sample.segments[0];
      const lines = model.version === 1 ? extractContext(sample.context) : extractCaretContext(sample);
      const values = candidates.map((candidate, candidateIndex) =>
        score({ sample, segment, segmentIndex: 0, candidate, candidateIndex }, lines));
      assert(values[sample.targets[0][0] === '回答' ? 0 : 1] > values[sample.targets[0][0] === '回答' ? 1 : 0]);
      const inputHistory = sample.context.split('\n')[0] + '\r\n先週\u2028今日\n作業は明日進めます。\n';
      const historySample = { ...sample, context: null, followingContext: null, visibleContext: [], inputHistory };
      const product = productScoring(historySample, { score });
      const historyValues = candidates.map((candidate, candidateIndex) =>
        product.score({ sample: historySample, segment, segmentIndex: 0, candidate, candidateIndex }));
      return [...values, ...historyValues];
    });
    const actual = execFileSync(nativeProbe, [binary], { encoding: 'utf8', windowsHide: true }).trim().split(/\s+/).map(Number);
    assert.equal(actual.length, expected.length);
    actual.forEach((value, i) => assert(Math.abs(value - expected[i]) <= 1e-10, `${value} != ${expected[i]}`));
  }
});
