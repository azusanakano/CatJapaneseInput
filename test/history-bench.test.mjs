// Pass staged Mozc roots to also verify the instrumented source copies.
import assert from 'node:assert/strict';
import { execFileSync, spawnSync } from 'node:child_process';
import {
  appendFileSync, copyFileSync, existsSync, mkdirSync, mkdtempSync, readdirSync, readFileSync, rmSync, writeFileSync,
} from 'node:fs';
import { tmpdir } from 'node:os';
import { dirname, join, resolve } from 'node:path';
import { test } from 'node:test';
import { once, prepare } from '../tools/benchmarks/history/build.mjs';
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

test('history traces, report and independent CSV verification', {
  skip: missing && !roots.length && 'requires a C++20 compiler on PATH',
}, t => {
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
  writeFileSync(csv, raw.replace(',deadline,', ',ai,'));
  assert.throws(() => check(dir), assert.AssertionError);
  writeFileSync(csv, raw.trimEnd().split(/\r?\n/).slice(0, -1).join('\n'));
  assert.throws(() => check(dir), /incomplete run/);
  writeFileSync(csv, raw);
  const summary = join(dir, 'summary.csv');
  writeFileSync(summary, readFileSync(summary, 'utf8').replace(',122.000000,', ',1.000000,'));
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
    if (/^BUILD_OSS = 6385$/m.test(readFileSync(copy('version.bzl'), 'utf8'))) {
      assert.equal(version.tag, '6385-rust');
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
