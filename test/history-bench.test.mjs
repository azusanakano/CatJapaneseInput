// Pass staged Mozc roots to also verify the instrumented source copies.
import assert from 'node:assert/strict';
import { execFileSync, spawnSync } from 'node:child_process';
import {
  appendFileSync, copyFileSync, existsSync, mkdirSync, mkdtempSync, readdirSync, readFileSync, rmSync, writeFileSync,
} from 'node:fs';
import { tmpdir } from 'node:os';
import { dirname, join, resolve } from 'node:path';
import { test } from 'node:test';
import { once, prepare, rustRelease } from '../tools/benchmarks/history/build.mjs';
import { check } from '../tools/benchmarks/history/check-results.mjs';

const roots = process.argv.slice(2);
const windows = process.platform === 'win32';
const compiler = windows ? 'cl.exe' : 'c++';
const missing = spawnSync(compiler, [windows ? '/?' : '--version'],
  { stdio: 'ignore' }).error?.code === 'ENOENT';

function scratch(t) {
  const dir = mkdtempSync(join(tmpdir(), 'catj-history-test-'));
  t.after(() => rmSync(dir, { recursive: true, force: true }));
  return dir;
}

test('history instrumentation requires a unique source anchor', () => {
  assert.throws(() => once('x', 'y', 'z'), /one exact anchor/);
  assert.throws(() => once('xx', 'x', 'z'), /one exact anchor/);
  assert.equal(once('abcd', 'bc', 'Z'), 'aZd');
});

test('shared Rust sources retain their own release and reject ambiguous version data', () => {
  const version = build => `MAJOR = 3\r\nMINOR = 35\r\nBUILD_OSS = ${build}\r\nBUILD = BUILD_OSS\r\nREVISION = 100`;
  assert.deepEqual(rustRelease(version(6384)), { tag: '6384-rust', ref: '0d1bea7 + review-2026-12-17' });
  for (const build of [6385, 6386, 6387]) {
    assert.deepEqual(rustRelease(version(build)), { tag: build + '-rust', ref: `3.35.${build}.100` });
  }
  assert.throws(() => rustRelease('BUILD_OSS = 6386'), /MAJOR/);
  for (const build of [6383, '6386x', 'bad = 6386', '6386\nBUILD_OSS = 6385']) {
    assert.throws(() => rustRelease(version(build)), /BUILD_OSS/);
  }
});

test('history traces, report and independent CSV verification', {
  skip: missing && !roots.length && 'requires a C++20 compiler on PATH',
}, async t => {
  assert.ok(!missing, windows ? 'Run in an x64 Native Tools Command Prompt with cl.exe on PATH'
    : 'A C++20 compiler (c++) is required on PATH');
  const cwd = scratch(t);
  const run = (cmd, args) => execFileSync(cmd, args, { cwd, stdio: 'inherit' });
  const exe = join(cwd, windows ? 'unit.exe' : 'unit');
  const include = join(import.meta.dirname, '../tools/benchmarks/history/native');
  const file = join(import.meta.dirname, 'history-bench/results_test.cc');
  run(compiler, windows
    ? ['/nologo', '/EHsc', '/utf-8', '/std:c++20', '/O2', '/I' + include, file, '/Fe:' + exe]
    : ['-std=c++20', '-O2', '-Wall', '-Wextra', '-Werror', '-pedantic', '-I' + include, file, '-o', exe]);
  run(exe, ['tables']);
  const dir = join(cwd, 'tables');
  assert.equal(check(dir).n, 128);

  await t.test('requires an unambiguous plan with complete decimal counts', () => {
    const path = join(dir, 'environment.txt');
    const plan = readFileSync(path, 'utf8');
    const withWarmup = plan.replace('N/cell', 'warmup cycles/block = 2   N/cell');
    writeFileSync(path, withWarmup);
    assert.equal(check(dir).n, 128);
    for (const changed of [
      plan.replace('N/cell = 128', 'N/cell = 128.5'),
      plan.replace('cycles/block', 'warmup cycles/block'),
      plan + plan,
    ]) {
      writeFileSync(path, changed);
      assert.throws(() => check(dir), /measurement plan/);
    }
    writeFileSync(path, plan);
  });

  const csv = join(dir, 'samples.csv');
  const raw = readFileSync(csv, 'utf8');
  const lines = raw.trimEnd().split(/\r?\n/);
  const header = lines[0].split(',');
  const corrupt = (field, value) => {
    const row = lines[1].split(','); // 0 KiB, no scoring
    row[header.indexOf(field)] = value;
    writeFileSync(csv, [lines[0], row.join(','), ...lines.slice(2)].join('\n'));
    assert.throws(() => check(dir), assert.AssertionError, field);
  };
  corrupt('compared', '1');
  corrupt('deadline_hit', '1');
  corrupt('entered', '2');
  corrupt('snapshot_bytes', '');
  await t.test('rejects unsafe integer counters even when they are not aggregated', () => {
    corrupt('candidates', '9007199254740993');
  });
  await t.test('an unentered engine cannot report candidate or model state', () => {
    const index = lines.findIndex(line => line.includes(',not_entered,'));
    assert.ok(index > 0);
    for (const field of ['candidates', 'segment_count', 'model_ready', 'lock_busy']) {
      const row = lines[index].split(',');
      row[header.indexOf(field)] = '1';
      writeFileSync(csv, lines.with(index, row.join(',')).join('\n'));
      assert.throws(() => check(dir), assert.AssertionError, field);
    }
  });
  writeFileSync(csv, raw.replace(',deadline,', ',ai,'));
  assert.throws(() => check(dir), assert.AssertionError);
  writeFileSync(csv, raw.trimEnd().split(/\r?\n/).slice(0, -1).join('\n'));
  assert.throws(() => check(dir), /incomplete run/);
  writeFileSync(csv, raw);
  const summary = join(dir, 'summary.csv');
  const valid = readFileSync(summary, 'utf8');
  for (const [field, value] of [
    ['history_kib', ''], ['ai_n', ' '], ['ai_n', '0.0000001'], ['delta_p95_ms_vs_0', ' '], ['n', '0x80'],
  ]) {
    await t.test(`rejects summary ${field}=${JSON.stringify(value)}`, () => {
      const table = valid.trimEnd().split(/\r?\n/);
      const row = table[1].split(',');
      row[table[0].split(',').indexOf(field)] = value;
      table[1] = row.join(',');
      writeFileSync(summary, table.join('\n'));
      assert.throws(() => check(dir), assert.AssertionError);
    });
  }
  writeFileSync(summary, valid.replace(',122.000000,', ',1.000000,'));
  assert.throws(() => check(dir), /p95_ms/);
});

const checked = ['engine/engine_converter.cc', 'engine/catj_reranker.cc', 'session/session.cc',
  'session/session_handler.cc', 'catj/catj_context_model.cc', 'win32/catj/input_history.cc'];
const model = 'catj/catj-model.bin';
const inputs = [...checked, 'engine/BUILD.bazel', 'session/BUILD.bazel', 'version.bzl', model];

for (const root of roots) {
  test(`history adapter isolates and validates the staged tree at ${root}`, t => {
    const tmp = scratch(t);
    // Only the temporary fixture is passed to the adapter or deliberately modified.
    const fixture = join(tmp, 'fixture');
    const original = file => resolve(root, 'src', file);
    const copy = file => join(fixture, 'src', file);
    const library = 'catj/catj_core.lib';
    if (existsSync(original(library))) {
      mkdirSync(dirname(copy(library)), { recursive: true });
      copyFileSync(original(library), copy(library));
    }
    for (const file of inputs) {
      mkdirSync(dirname(copy(file)), { recursive: true });
      copyFileSync(original(file), copy(file));
    }
    const before = readdirSync(fixture, { recursive: true }).sort();
    assert.throws(() => prepare(fixture, fixture), /outside the source tree/);
    const { src, version, core } = prepare(fixture, tmp);
    const build = readFileSync(copy('version.bzl'), 'utf8').match(/^BUILD_OSS = (\d+)$/m)?.[1];
    if (Number(build) >= 6385) {
      assert.equal(version.tag, build + '-rust');
      assert.equal(version.ref, `3.35.${build}.100`);
      assert.ok(readFileSync(join(src, 'session/catj_bench_build.h'), 'utf8').includes(version.ref));
    }
    if (version.tag.endsWith('-rust')) {
      assert.match(core, /^[a-f0-9]{64}$/);
      assert.ok(readFileSync(join(src, 'session/catj_bench_build.h'), 'utf8').includes(core));
    }
    t.diagnostic(`Matched CatJapaneseInput ${version.tag} (${version.ref})`);
    assert.deepEqual(readdirSync(fixture, { recursive: true }).sort(), before);
    for (const file of inputs) {
      assert.ok(readFileSync(copy(file)).equals(readFileSync(original(file))), file);
    }
    for (const [file, anchor] of [
      ['engine/engine_converter.cc', 'observed.compared ='],
      ['engine/catj_reranker.cc', 'event.expired ='],
      ['session/session.cc', 'event.bytes ='],
      ['engine/BUILD.bazel', 'name = "catj_bench_trace"'],
      ['session/BUILD.bazel', 'name = "catj_history_bench"'],
    ]) {
      assert.equal(readFileSync(join(src, file), 'utf8').split(anchor).length, 2, file);
    }
    // Restore the valid input after each mutation so every digest is tested independently.
    for (const file of checked) {
      appendFileSync(copy(file), '\n// unknown revision');
      assert.throws(() => prepare(fixture, tmp), /Unsupported|Unexpected staged source/, file);
      copyFileSync(original(file), copy(file));
    }
    const bytes = readFileSync(copy(model));
    const corrupt = Buffer.from(bytes);
    corrupt[0] |= 0x80;
    writeFileSync(copy(model), corrupt);
    assert.throws(() => prepare(fixture, tmp), /CATJINT8/);
    for (const mode of [1, 2]) { // conversion only, prediction only
      bytes[80] = mode;
      writeFileSync(copy(model), bytes);
      assert.throws(() => prepare(fixture, tmp), /BOTH/);
    }
    writeFileSync(copy(model), bytes.subarray(0, 16));
    assert.throws(() => prepare(fixture, tmp), /CATJINT8/);
  });
}
