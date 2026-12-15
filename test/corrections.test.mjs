import assert from 'node:assert/strict';
import { execFileSync, spawnSync } from 'node:child_process';
import { mkdtempSync, readdirSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { before, describe, test } from 'node:test';
import { evaluateCases } from '../lib/evaluate.mjs';
import { controls, evaluateProfiles, prepareProfiles } from '../tools/benchmarks/correction/evaluate.mjs';
import { withProbe } from '../tools/benchmarks/correction/native.mjs';
import { readSampleFile } from '../tools/samples.mjs';

const base = {
  id: 'bridge', reading: 'はし', candidates: ['橋', '端', '箸'],
  train: { method: 'select', choice: '箸' }, probes: [{ target: '箸' }],
};
const prepare = (...items) => prepareProfiles(items.map((sample, i) => ({ sample, line: i + 1 })));

test('reject bad labels, duplicate profiles and frames that would be misclassified', () => {
  assert.throws(() => prepare(base, base), /line 2: duplicate profile/);
  assert.throws(() => prepare({ ...base, probes: [{ target: '橋' }] }), /identical neighboring/);
  assert.throws(() => prepare({ ...base, candidates: ['橋', '端'] }), /absent/);
  assert.throws(() => prepare({ ...base, train: { ...base.train, choice: '橋' } }), /must change/);
  assert.throws(() => prepare({ ...base, probes: [{ target: '箸', lef: ['a', 'a'] }] }), /unexpected/);
  assert.throws(() => prepare({ ...base, reading: 'a\nb' }), /control/);
  assert.throws(() => prepare({ ...base, probes: [] }), /probe required/);
  assert.throws(() => evaluateProfiles([], null, 0), /limit/);
});

test('a control already wrong before training never counts as newly harmed', () => {
  const wrong = { correct: false, first: '端', rank: 2, operations: 2, completed: true };
  const result = controls([{ id: 'a', learned: true, choice: '箸',
    before: wrong, after: { ...wrong, first: '箸' } }]);
  assert.equal(result.unlearned, 0);
  assert.equal(result.eligible, 0);
  assert.equal(result.harmed, 0);
  assert.equal(result.mislearningRate, null);
  assert.equal(result.before.wrongChoiceRate, 0);
  assert.equal(result.after.wrongChoiceRate, 1);
  assert.equal(controls([]).after.meanRank, null);
  assert.equal(controls([]).before.accuracy, null);
});

test('reject ambiguous NFC duplicates and use the original selected surface for the native commit', () => {
  const voiced = { ...base, reading: 'ば', candidates: ['場', 'は\u3099'],
    train: { method: 'select', choice: 'ば' }, probes: [{ target: 'ば' }] };
  assert.throws(() => prepare({ ...voiced, candidates: ['場', 'ば', 'は\u3099'] }), /duplicate candidate/);
  const [profile] = prepare(voiced);
  assert.equal(profile.train.choice, 'は\u3099');
  assert.equal(profile.probes[0].group, 'repeat');
});

test('retyping requires one complete and readable commit after ordinary ranking', () => {
  const retype = { ...base, train: { method: 'retype', choice: '箸' } };
  for (const attrs of [{ reading: 'べつ' }, { attributes: ['COMMAND_CANDIDATE'] },
    { consumption: 'partial' }, { attributes: ['PARTIALLY_KEY_CONSUMED'] },
    { convertedSegmentCount: 2 }]) {
    assert.throws(() => prepare({ ...retype, candidates: [{ value: '橋', ...attrs }] }),
      /line 1:.*retype/);
  }
  assert.doesNotThrow(() => prepare({ ...retype, candidates: [
    { value: '橋', reading: 'ハシ', attributes: ['USER_DICTIONARY'] },
  ] }));
});

test('CLI rejects invalid operation limits before building', () => {
  const cli = join(import.meta.dirname, '../tools/evaluate-corrections.mjs');
  assert.throws(() => execFileSync(process.execPath, [cli, '--operation-limit', '-1'],
    { stdio: 'pipe' }), error => error.status === 1 && /argument|positive integer/u.test(error.stderr));
});

const commands = process.platform === 'win32' ? ['cl.exe'] : ['cc', 'c++'];
const missing = [...commands, 'cargo'].some(cmd => spawnSync(cmd, [cmd === 'cl.exe' ? '/?' : '--version'],
  { stdio: 'ignore' }).error?.code === 'ENOENT');

describe('native correction replay (fixed candidates)', {
  skip: missing && 'requires Cargo and C11 and C++20 compilers on PATH',
}, () => {
  let report, reversed, profiles, special, limited, withHistory, voiced, interference;
  before(async () => {
    const fixture = await readSampleFile(new URL('fixtures/corrections.jsonl', import.meta.url));
    profiles = prepareProfiles(fixture.rows);
    const flags = [
      { kind: 'protected' }, { attributes: ['USER_DICTIONARY'] }, { consumption: 'partial' },
      { attributes: ['PARTIALLY_KEY_CONSUMED'] }, { convertedSegmentCount: 2 }, { reading: 'べつ' },
    ];
    const probes = flags.map(flag => ({ target: '箸', candidates: ['橋', { value: '箸', ...flag }] }));
    probes.push({ target: '箸', fixed: true }, { target: '箸', candidates: ['橋'] },
      { target: '箸', candidates: ['端', '箸'] },
      { target: '箸', candidates: [{ value: '橋', kind: 'protected' }, '箸'] },
      { target: '箸', candidates: ['橋', 'a', 'b', 'c', 'd', 'e', 'f', 'g', '箸'] });
    const noAck = { ...base, id: 'no-ack', train: { ...base.train, confirmed: false } };
    const blocked = { ...base, id: 'blocked', candidates: ['橋', { value: '箸', convertedSegmentCount: 2 }] };
    const history = { ...base, id: 'history', candidates: ['端', '橋', '箸'],
      train: { ...base.train, inputHistory: '川に橋を架ける' },
      probes: [{ target: '箸', inputHistory: '川に橋を架ける' }, { target: '箸' }] };
    const root = mkdtempSync(join(tmpdir(), 'catj test 日本語-'));
    const variable = process.platform === 'win32' ? 'TEMP' : 'TMPDIR';
    const saved = process.env[variable];
    try {
      process.env[variable] = root;
      withProbe(replay => {
        report = evaluateProfiles(profiles, replay);
        reversed = evaluateProfiles(profiles.toReversed(), replay);
        special = evaluateProfiles(prepare({ ...base, probes }, noAck, blocked), replay);
        limited = evaluateProfiles(prepare(base), replay, 2);
        withHistory = evaluateProfiles(prepare(history), replay);
        voiced = evaluateProfiles(prepare({
          id: 'voiced', reading: 'ば', candidates: ['場', 'ば'],
          train: { method: 'select', choice: 'ば', left: ['ことばの', '言葉の'] },
          probes: [
            { left: ['ことばの', '言葉の'], candidates: ['場', 'は\u3099'], target: 'ば' },
            { left: ['そのことばの', 'その言葉の'], candidates: ['場', 'は\u3099'], target: '場' },
          ],
        }), replay);
        const pair = { ...base, train: { method: 'retype', choice: '箸',
          inputHistory: '食事の支度', candidates: [{ value: '橋', reading: 'ハシ' }] },
          probes: [{ inputHistory: '川を渡る', target: '橋' }] };
        interference = evaluateProfiles(prepare(pair, {
          ...pair, id: 'no-confirm', train: { ...pair.train, confirmed: false },
        }), replay);
      });
      assert.deepEqual(readdirSync(root), []);
    } finally {
      if (saved === undefined) delete process.env[variable];
      else process.env[variable] = saved;
      rmSync(root, { recursive: true, force: true });
    }
  });

  test('measures both confirmed routes, counts missing gold and reproduces the operation policy', () => {
    assert.equal(report.profileCount, 10);
    assert.equal(report.learnedProfiles, 10);
    assert.equal(report.all.cases, 40);
    assert.equal(report.all.before.firstCorrect, 20);
    assert.equal(report.all.after.firstCorrect, 34);
    assert.equal(report.all.before.meanRank, 69 / 39);
    assert.equal(report.all.after.meanRank, 47 / 39);
    assert.equal(report.all.before.operations, 127);
    assert.equal(report.all.after.operations, 92);
    assert.equal(report.repeat.after.firstCorrect, 10);
    assert.equal(report.transfer.after.missing, 1);
    assert.equal(report.cases.find(r => r.id === 'seat/2').after.operations, 40);
    for (const method of ['select', 'retype']) assert.equal(report.byMethod[method].all.cases, 20);
    const poem = report.cases.find(r => r.id === 'poem/1');
    assert.equal(poem.before.operations, 4); // Right, Down twice, Enter
    assert.equal(poem.after.operations, 1);
    assert.equal(limited.all.before.operations, 2);
    assert.equal(limited.all.before.unfinished, 1);
    assert.equal(limited.all.after.unfinished, 0);
  });

  test('blocks the five one-sided collisions while retaining supported transfers', () => {
    assert.equal(report.controls.cases, 20);
    assert.equal(report.controls.unlearned, 0);
    assert.equal(report.controls.eligible, 19);
    assert.equal(report.controls.mislearningRate, 0);
    assert.equal(report.controls.after.wrongChoiceRate, 0);
    assert.equal(report.distinct.harmed, 0);
    assert.equal(report.overlap.cases, 5);
    assert.equal(report.overlap.harmed, 0);
    assert.equal(report.transfer.after.firstCorrect, 5);
    assert.deepEqual(report.cases
      .filter(r => r.group === 'transfer' && !r.before.correct && r.after.correct)
      .map(r => r.id), ['poem/2', 'thaw/2', 'return/2', 'cut/2']);
    assert.equal(report.cases.find(r => r.id === 'short/2').after.rank, 2);
    assert.equal(report.cases.find(r => r.id === 'nose/3').after.first, '花');
    assert.equal(report.cases.find(r => r.id === 'chopsticks/3').after.rank, 1);
  });

  test('NFC-equivalent promotion counts for rank, accuracy, operation cost and interference', () => {
    assert.equal(voiced.cases[0].before.rank, 2);
    assert.equal(voiced.cases[0].after.rank, 1);
    assert.equal(voiced.cases[0].after.correct, true);
    assert.equal(voiced.cases[0].after.operations, 1);
    assert.equal(voiced.controls.after.wrongChoice, 1);
    assert.equal(voiced.controls.harmed, 1);
  });

  test('separates changed histories under identical readings and excludes failed learning from risk', () => {
    assert.equal(interference.controls.cases, 2);
    assert.equal(interference.sameReadings.cases, 2);
    assert.equal(interference.controls.before.firstCorrect, 2);
    assert.equal(interference.controls.eligible, 1);
    assert.equal(interference.controls.unlearned, 1);
    assert.equal(interference.controls.mislearningRate, 1);
    assert.deepEqual(interference.controls.harmedIds, ['bridge/1']);
    assert.equal(controls([interference.cases[1]]).mislearningRate, null);
    assert.equal(interference.cases[1].before.first, interference.cases[1].after.first);
    const [profile] = prepare({ ...base,
      train: { ...base.train, left: ['あめの', '飴の'] },
      probes: [{ left: ['あめの', '雨の'], target: '橋' }] });
    assert.equal(profile.probes[0].group, 'sameReadings');
  });

  test('isolates profiles, ignores unconfirmed or ineligible choices, never mutates probe inputs', () => {
    assert.deepEqual(reversed.all, report.all);
    const byId = rows => Object.fromEntries(rows.map(row => [row.id, row]));
    assert.deepEqual(byId(reversed.cases), byId(report.cases));
    assert.deepEqual(special.training.map(row => row.entries), [1, 0, 0]);
    for (const c of special.cases) {
      if (c.id === 'bridge/11') {
        assert.equal(c.before.rank, 9);
        assert.equal(c.after.rank, 1);
      } else assert.deepEqual(c.before, c.after, c.id);
    }
    assert.equal(profiles[0].probes[0].segments[1].candidates[0].value, '読む');
  });

  test('freezes --product history and uses that result as the rejected form', () => {
    assert.equal(withHistory.training[0].rejected, '橋');
    assert.equal(withHistory.cases[0].before.first, '橋');
    assert.equal(withHistory.cases[0].after.first, '箸');
    assert.equal(withHistory.cases[1].after.first, '端');
    const sample = { mode: 'conversion', inputHistory: '川に橋を架ける', targets: [['箸']],
      segments: [{ reading: 'はし', candidates: ['端', '橋', '箸'].map((value, id) =>
        ({ id, reading: 'はし', value })) }] };
    const { product } = evaluateCases([sample], { product: true }).conversion;
    assert.equal(product.totalOperations, withHistory.cases[0].before.operations);
  });
});
