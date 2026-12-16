// Run the same captured cases against one or more checkouts, alternating
// order so that the first implementation does not always get the cold CPU.
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { pathToFileURL } from 'node:url';
import { readSampleFile } from '../../tools/samples.mjs';

const [capture, weights, ...roots] = process.argv.slice(2);
if (!roots.length) throw Error('Usage: node model-bench.mjs capture.jsonl model.json checkout [checkout...]');
const { bytes, rows } = await readSampleFile(capture);
const samples = rows.map(row => row.sample);
const model = JSON.parse(readFileSync(weights, 'utf8'));
const { dictionarySha256 } = model;
const sha = value => createHash('sha256').update(value).digest('hex');
assert.equal(sha(bytes), model.trainingSourceSha256);
const benchmarks = [];
let rankingSha256;
for (const root of roots) {
  const load = name => import(pathToFileURL(resolve(root, 'lib', name + '.mjs')));
  const { trainModel, loadModel } = await load('model');
  const { evaluateCases } = await load('evaluate');
  const { rankCase } = await load('ranking');
  const { productScoring } = await load('product');
  const score = loadModel(model, { dictionarySha256 });
  const options = { model: { score, dictionarySha256 }, product: true };
  const ranked = samples.map(sample => rankCase(sample, productScoring(sample, options.model)));
  const digest = sha(JSON.stringify(ranked));
  rankingSha256 ??= digest;
  assert.equal(digest, rankingSha256, 'candidate order or promotion mismatch');
  benchmarks.push({
    train: () => trainModel(samples, { dictionarySha256, epochs: 10, seed: 9 }),
    evaluate: () => evaluateCases(samples, options),
  });
}

const output = { node: process.version, rows: rows.length, source: sha(bytes), rankingSha256 };
for (const task of ['train', 'evaluate']) {
  const order = benchmarks.map((_, i) => i);
  const timings = order.map(() => []);
  let expected;
  for (let round = -1; round < 6; ++round) {
    for (const i of round % 2 ? order.toReversed() : order) {
      const run = benchmarks[i][task];
      const start = performance.now();
      const result = run();
      const elapsed = performance.now() - start;
      const digest = sha(JSON.stringify(result));
      expected ??= digest;
      assert.equal(digest, expected, task + ' output mismatch');
      if (round >= 0) timings[i].push(elapsed);
    }
  }
  output[task] = { sha256: expected, milliseconds: timings };
}
console.log(JSON.stringify(output, null, 2));
