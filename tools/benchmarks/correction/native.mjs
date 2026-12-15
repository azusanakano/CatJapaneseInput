import { execFileSync } from 'node:child_process';
import { copyFileSync, mkdirSync, mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, resolve } from 'node:path';
import { isProtectedCandidate } from '../../../lib/candidate.mjs';

const native = resolve(import.meta.dirname, '../../../native/mozc');
const windows = process.platform === 'win32';

function build(directory) {
  // Match the staged include layout without modifying either checkout.
  const catj = join(directory, 'catj');
  mkdirSync(catj);
  for (const name of ['catj_context_model.h', 'catj_correction_history.h']) {
    copyFileSync(join(native, name), join(catj, name));
  }
  const utf8 = join(native, 'third_party/utf8proc');
  const includes = [directory, join(import.meta.dirname, 'standalone'), native, utf8];
  const sources = ['catj_context_model.cc', 'catj_rust.cc', 'catj_correction_history.cc',
    'catj_commit_tracker.cc', 'engine/catj_reranker.cc'].map(file => join(native, file));
  sources.push(join(import.meta.dirname, 'probe.cc'));
  const exe = join(directory, windows ? 'probe.exe' : 'probe');
  const c = join(utf8, 'utf8proc.c');
  function compile(command, args) {
    try {
      execFileSync(command, args, { cwd: directory, windowsHide: true, timeout: 180_000 });
    } catch (error) {
      const detail = error.code === 'ENOENT' ? 'compiler not found' :
        [error.stdout, error.stderr].join('\n').trim() || error.message;
      throw new Error(`${command}: ${detail} (see --help for build requirements)`);
    }
  }
  const crate = join(native, 'rust');
  const target = join(crate, 'target');
  const triple = 'x86_64-pc-windows-msvc';
  compile('cargo', ['build', '--locked', '--offline', '--release',
    '--manifest-path', join(crate, 'Cargo.toml'), '--target-dir', target,
    ...(windows ? ['--target', triple] : [])]);
  if (windows) {
    const common = ['/nologo', '/MD', '/utf-8', '/DUTF8PROC_STATIC', ...includes.map(path => '/I' + path)];
    compile('cl.exe', [...common, '/std:c11', '/c', c]);
    compile('cl.exe', [...common, '/std:c++20', '/EHsc', ...sources, 'utf8proc.obj',
      join(target, triple, 'release', 'catj_core.lib'), 'kernel32.lib', 'ntdll.lib',
      'userenv.lib', 'ws2_32.lib', 'dbghelp.lib', 'synchronization.lib', '/Fe' + exe]);
  } else {
    const common = ['-DUTF8PROC_STATIC', ...includes.map(path => '-I' + path)];
    compile('cc', [...common, '-std=c11', '-c', c, '-o', 'utf8proc.o']);
    compile('c++', [...common, '-std=c++20', ...sources, 'utf8proc.o',
      join(target, 'release', 'libcatj_core.a'), '-lpthread', '-ldl', '-lm', '-o', exe]);
  }
  return exe;
}

function encode({ segments, focus }) {
  const fields = [segments.length, focus];
  for (const segment of segments) {
    fields.push(segment.reading, Number(!!segment.fixed), segment.candidates.length);
    for (const c of segment.candidates) {
      const partial = c.consumption === 'partial' || c.attributes?.includes('PARTIALLY_KEY_CONSUMED');
      fields.push(c.reading, c.value, Number(isProtectedCandidate(c)), Number(!!partial),
        c.convertedSegmentCount ?? 0);
    }
  }
  return fields.map(field => JSON.stringify(field)).join(' ');
}

function replay(exe, root, { train, probes }) {
  // Never use fixture IDs or a path supplied by a caller as profile names.
  const cwd = mkdtempSync(join(root, 'profile-'));
  const input = [
    [train.method, JSON.stringify(train.choice), Number(train.confirmed)].join(' '),
    encode(train), probes.length, ...probes.map(encode), '',
  ].join('\n');
  const lines = execFileSync(exe, [], {
    cwd, input, encoding: 'utf8', windowsHide: true, timeout: 30_000, maxBuffer: 16 * 1024 ** 2,
  }).trimEnd().split(/\r?\n/u);
  if (!/^[01]$/u.test(lines[0]) || lines.length !== 1 + probes.length * 2) {
    throw new Error('unexpected native response');
  }
  const orders = probes.map(({ segments, focus }, i) => {
    const count = segments[focus].candidates.length;
    function order(line, baseline) {
      const slots = line.split(' ').map(Number);
      if (slots.length !== count || new Set(slots).size !== count ||
          slots.some((n, j) => !Number.isInteger(n) || n < 0 || n >= count || (baseline && n !== j))) {
        throw new Error('invalid native candidate permutation');
      }
      return slots;
    }
    return { before: order(lines[2 * i + 1], true), after: order(lines[2 * i + 2], false) };
  });
  return { entries: Number(lines[0]), orders };
}

export function withProbe(run) {
  const root = mkdtempSync(resolve(tmpdir(), 'catj-corrections-'));
  try {
    const exe = build(root);
    return run(profile => replay(exe, root, profile));
  } finally {
    rmSync(root, { recursive: true, force: true });
  }
}
