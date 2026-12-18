// Compare two native binaries built with the same driver and model.
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { mkdtempSync, readFileSync, rmSync } from 'node:fs';
import { cpus, tmpdir } from 'node:os';
import { join, resolve } from 'node:path';

const [before, after] = process.argv.slice(2);
assert(before && after, 'node compare.mjs before.exe after.exe');
const binaries = { before: resolve(before), after: resolve(after) };
const sha = bytes => createHash('sha256').update(bytes).digest('hex');
// Three balanced blocks keep one slow process from dominating the tail.
const block = ['before', 'after', 'after', 'before', 'after', 'before', 'before', 'after'];

const order = Array(3).fill(block).flat();

function run(exe, input, words) {
  const scratch = mkdtempSync(join(tmpdir(), 'catj-ab-'));
  try {
    const result = spawnSync(exe, [], {
      input, cwd: scratch, windowsHide: true, timeout: 180_000,
      env: { ...process.env, TMP: scratch, TEMP: scratch, TMPDIR: scratch },
      encoding: 'utf8', maxBuffer: 8 * 1024 * 1024,
    });
    assert.equal(result.status, 0, String(result.error ?? result.stderr));
    const lines = result.stdout.trimEnd().split(/\r?\n/).map(row => row.split('\t'));
    const out = { first: [], repeat: [], learned: [], pairs: [] };
    for (let lap = 0; lap < 6; lap++) {
      if (lap === 3) {
        for (const [kana] of words) {
          const [op, reading, success] = lines.shift();
          assert.deepEqual([op, reading], ['learn', kana]);
          assert.match(success, /^[01]$/);
          if (success === '1') out.learned.push(kana);
        }
      }
      const rows = lap < 3 ? out.first : out.repeat;
      for (const [kana, target] of words) {
        const line = lines.shift();
        assert.equal(line.length, 9);
        assert.deepEqual(line.slice(0, 3), [String(lap), kana, target]);
        const times = line.slice(3, 6).map(Number);
        assert(times.every(n => Number.isSafeInteger(n) && n > 0));
        rows.push({
          target, times, early: line[6].split('|').slice(0, 3),
          full: line[7].split('|').slice(0, 3), conversion: line[8],
        });
      }
    }
    assert.equal(lines.length, 2);
    for (const [prev, target] of [['シャツ', '洗濯'], ['項目', '選択']]) {
      const [op, key, candidates] = lines.shift();
      assert.deepEqual([op, key], ['pair', prev]);
      out.pairs.push(candidates.split('|')[0] === target);
    }
    return out;
  } finally {
    rmSync(scratch, { recursive: true, force: true, maxRetries: 3 });
  }
}

function summary(rows) {
  const report = { n: rows.length };
  for (const [i, measure] of ['early', 'full', 'conversion'].entries()) {
    const times = rows.map(row => row.times[i]).sort((a, b) => a - b);
    const ms = p => times[Math.ceil(p * times.length) - 1] / 1e6;
    const result = { p50_ms: ms(0.5), p95_ms: ms(0.95) };
    if (measure === 'conversion') {
      result.top1 = rows.filter(r => r.conversion === r.target).length;
    } else {
      result.top1 = rows.filter(r => r[measure][0] === r.target).length;
      result.top3 = rows.filter(r => r[measure].includes(r.target)).length;
    }
    report[measure] = result;
  }
  return report;
}

const report = {
  cpu: cpus()[0].model, order, driver: sha(readFileSync(join(import.meta.dirname, 'words_bench.cc'))),
  before: sha(readFileSync(binaries.before)), after: sha(readFileSync(binaries.after)),
};
const combined = { before: [], after: [] };
for (const name of ['words', 'holdout']) {
  const input = readFileSync(join(import.meta.dirname, name + '.tsv'), 'utf8');
  const words = input.trim().split(/\r?\n/).map(row => row.split('\t').slice(2));
  assert.equal(new Set(words.map(w => w[0])).size, words.length);
  const data = { before: [], after: [] };
  const result = { sha256: sha(input), words: words.length };
  for (const key of order) {
    console.error(name, key, data[key].length + 1);
    data[key].push(run(binaries[key], input, words));
  }
  for (const [key, runs] of Object.entries(data)) {
    combined[key].push(...runs);
    for (const r of runs) assert.deepEqual(r.learned, runs[0].learned);
    const pairs = runs.flatMap(r => r.pairs);
    result[key] = {
      learnedPerRun: runs[0].learned.length,
      first: summary(runs.flatMap(r => r.first)),
      repeat: summary(runs.flatMap(r => r.repeat)),
      pairs: { n: pairs.length, top1: pairs.filter(Boolean).length },
      repeatSpaceP95ByRun_ms: runs.map(r => summary(r.repeat).conversion.p95_ms),
    };
  }
  assert.deepEqual(data.before[0].learned, data.after[0].learned);
  const changes = {};
  for (const [i, [, target]] of words.entries()) {
    const correct = runs => runs.flatMap(r => r.repeat)
      .filter((row, j) => j % words.length === i && row.early[0] === target).length;
    const delta = correct(data.after) - correct(data.before);
    if (delta) changes[target] = delta;
  }
  result.repeatEarlyTop1DeltaByTarget = changes;
  report[name] = result;
}
report.combined = {};
for (const [key, runs] of Object.entries(combined)) {
  report.combined[key] = {
    first: summary(runs.flatMap(r => r.first)),
    repeat: summary(runs.flatMap(r => r.repeat)),
  };
}
console.log(JSON.stringify(report, null, 2));
