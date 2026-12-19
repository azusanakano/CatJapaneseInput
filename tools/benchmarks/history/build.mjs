// Build an instrumented *copy* of a fully staged CatJapaneseInput/Mozc tree.
// Node.js 24, no npm install. Nothing in the supplied checkout is written.
import fs from 'node:fs';
import path from 'node:path';
import {createHash} from 'node:crypto';
import {execFileSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {isDeepStrictEqual} from 'node:util';

const home = path.dirname(fileURLToPath(import.meta.url));
const sha = data => createHash('sha256').update(data).digest('hex');
const read = p => fs.readFileSync(p, 'utf8').replace(/^\uFEFF/, '').replace(/\r\n/g, '\n');
const writeNew = (p, data) => fs.writeFileSync(p, data, {flag: 'wx'});
const originalModelSource = '6c224808b7a8b74cd666f369ab461e23e587e7600635250b2f27584d283a52a9';
const optimizedModelSource = '8013c8600eb181c0ddfddf66a99038c6df4d8dafea1a4ed99eafe02f727ead8b';
const engine6382 = {
  tag:'6382',
  converter:'104597c5368aede5a807bc44912e277e1cb6d6cc73a056295c4ac4009028765c',
  session:'4059291a521e17f7ac651f3b55f2f1a76fb70cf640bb1cc812d80825f12a6d9b',
  history:'bf50379dfb483238f0d3f1e32458559c5911a129ec73e7c197e260e032855757',
};
const reviewed = {tag:'6382-review', ref:'fda3613 + review-2026-12-15',
   modelSource:'a9a31812b254439a90e70bf3a90c42752ed66e793f1cadce848d7e34f8768fcd',
   converter:'6c7762f7026b02ffce93ce8880acfaa3ee6a4d2f2ac906ad70fad0de6620b88d',
   session:'a9722aa75b79a2c7790db762beaa4ee987d7bdb85ed513120ece4ecaf8f34b42',
   history:'d4a6087413ace05cb8b9bc12a92f52f96a530ab1d6736187ffc344b1c588db95',
   handler:'ac710b1e5fd1b93a64f0de8d7f9f133d4ded43b40d703919efeb4a72d0c6f111',
   reranker:'be625527de93b9d10de4511769b0ae2bfc01a24f15f306d7ff63c93f87fee4fb'};
const optimizedRust = {...reviewed, tag:'6383-rust', ref:'af9aef2 + optimized Rust',
   modelSource:'8aeadca37a52b1184195f4849953c65d60b5c8bac35cfedb5c916021204e12c7'};
const cachedHistory = {...optimizedRust, ref:'032c032 + cached history',
   converter:'406821124db3d3b865694b16cc264453ff33a75a33aa05968afa53f5167059d2',
   modelSource:'26d079c8b991052231a3bc8d406516a526799cd3758eb82fb5963ac0ae2bf2a8',
   session:'dac4063e10c109c19f2d6dd3417a5d6b61ef9c41b812fc980685c92e0e639f20',
   history:'66eb2b524104af6bc78ebbc128df50544e78339ef7715f732ce9269b40e67c66'};
const optimizedHistory = {...cachedHistory, ref:'032c032 + optimized history and commits',
   modelSource:'91d473c057b2f5a4a9b829a694e5336034bcf9140d5cb588af32995e5f78ba50'};
const rustContext = {...optimizedHistory, ref:'032c032 + Rust context, ranking and history',
   converter:'ebbe306658d3a6b189fbaf6c1ee6a8ebfaf7fc59f0a2bf7c5fbf641363f55e95',
   session:'6fe2e8ca8b707090f834c6a2d6c03b65e200c02d9db9c98e9c1f5a9dc09c66d9',
   modelSource:'c791bf451aada2ea40bddba448bed9995efa19162efa30f19dae454b53c06f9b',
   history:'e52235d1e22a4108ae16aae3a413b70f816cf8f8ad158024ce0f882ca416cfd5',
   reranker:'9ad68b59a407a971031ddb8db907ab14a992c7d5b9b34b98508565f101a7f824'};
const reviewed6384 = {...rustContext, tag:'6384-rust', ref:'60ed404 + review-2026-12-16',
   modelSource:'4720479b335229a7ec5fbf10edddfbd8461a937459ea9b3e0cec29ada1b22111',
   converter:'ef6bf2c9c0723fab98806c9320872740070131e771f150aa5cc786a82439bd3a',
   session:'3096db637c27fc918f7600a28284a2b64d2a99748cfd3a16dcfb6c518d12ffcd'};
const optimized6384 = {...reviewed6384, ref:'0d1bea7 + review-2026-12-17',
   modelSource:'be980cba7833da33f016a4be7696fc211c73b2ee0296c8f4e161302b49d1e1a7'};
const wordMemory = {...optimized6384,
   converter:'3b849b36494ac8dd3005af9b29305a93c873025154bcc4c739a94c5b45f6cd5d',
   session:'d6d88d6f6c0a9a834262b2ec42eccdd7859f7f7f73cf3645217a4ffd59aa7e71',
   handler:'07c513a02cec5ca0dbf260f63399e5be9eae0b47195648bbba01affd2202c202',
   reranker:'310c42172c27eb2e48d7438ac3580b3e781d48528e75a1173fc9dc3cfba7065a',
   history:'54e4314b2ce1fb5128ad4491ab154c4e6ae43cb229341b884c8d213c13211e78'};
const documentAwareWords = {...wordMemory,
   session:'a48c8feea4486e471ecca7488d856df7b925e7f18dbbc6ad34e8fe56c3dbad91'};
const efficiencyMode = {...documentAwareWords,
   session:'23e64c206c9f951e56ec1c99e8225f4ca5477b95b7f92a958aaae22fb7702ddf',
   history:'dc806c04e22cdc12fa50edba8fcf7535b6480f8b2481ab08a313a6641a843951'};
const verifiedCommands = {...efficiencyMode, session:'a6643413dbe3e85a76fde6d804310fdb956ddb3079aaba3bb82879462ea83ce9'};
const versions = [
  verifiedCommands,
  efficiencyMode,
  documentAwareWords,
  wordMemory,
  optimized6384,
  reviewed6384,
  rustContext,
  {...optimizedHistory, ref:'032c032 + segment tracking',
   session:'72177366fd6de0ec6cbde0d01af0bf96d403d4f2f11f1bd6be0aab77e4627291'},
  optimizedHistory,
  cachedHistory,
  {...optimizedRust, ref:'af9aef2 + optimized Rust tracker',
   session:'8f4051050fad9cba10d4200758d43b6183943fe86a1e26a81d931f57435dc67d'},
  optimizedRust,
  {...reviewed, tag:'6383-rust', ref:'af9aef2 + Rust',
   modelSource:'9e030e0e6216d5bd5d12d30b53e0d9f2ed88711bdebdb46a002702f327bed442'},
  reviewed,
  {tag:'6380', ref:'e5228fbdb87de80b92a301414d6429410a9e342d',
   modelSource:originalModelSource,
   converter:'2e2244a25353764cd2f7074dafb4688eb4c3e40f1adbec6619e0c2b42310f675',
   session:'1a34884fc27fda49f84a49f7448feff6723647da86cc14a6b70c29b56de889c8',
   history:'273c53687be62c3d97f32c38fbf7cb70b9b31bd61924bffb9de63a3b06831423'},
  {tag:'6382', ref:'00c67920d65aca22704b12bb023362983bd16bca',
   modelSource:originalModelSource,
   converter:'bdae9813c7bc16e176789fc9262035cb94e4c6c8ae1a9d651e8f09571c67f346',
   session:'4059291a521e17f7ac651f3b55f2f1a76fb70cf640bb1cc812d80825f12a6d9b',
   history:'bf50379dfb483238f0d3f1e32458559c5911a129ec73e7c197e260e032855757'},
  {...engine6382, ref:'5e017005fa793404c589ee44e3924f13d0b0540a', modelSource:originalModelSource},
  {...engine6382, ref:'0b3dcd102012e96dd3fb0be9467222fb0bca74e7 + catj_context_model.cc@' + optimizedModelSource,
   modelSource:optimizedModelSource},
];

// Optimized 6384 and later releases can share the six instrumented files.
// Keep the historical development label for the original 6384 tree.
export function rustRelease(source) {
  const lines = source.split(/\r?\n/).map(line => line.split('=').map(part => part.trim()));
  const parts = ['MAJOR', 'MINOR', 'BUILD_OSS', 'REVISION'].map(field => {
    const matches = lines.filter(([name]) => name === field);
    const value = matches[0]?.[1];
    if (matches.length !== 1 || matches[0].length !== 2 ||
        !/^(0|[1-9]\d*)$/.test(value) || !Number.isSafeInteger(Number(value))) {
      throw Error('Invalid ' + field + ' in version.bzl');
    }
    return value;
  });
  const build = parts[2];
  if (Number(build) < 6384) throw Error('Unexpected BUILD_OSS in version.bzl');
  const ref = parts.join('.');
  return {tag:build + '-rust', ref:ref === '3.35.6384.100' ? optimized6384.ref : ref};
}

export function inspect(src) {
  const hash = file => sha(read(path.join(src, file)));
  const digest = hash('engine/engine_converter.cc');
  const modelSource = hash('catj/catj_context_model.cc');
  const session = hash('session/session.cc');
  let version = versions.find(v => v.converter === digest && v.modelSource === modelSource && v.session === session);
  if (!version) throw Error('Unsupported engine_converter.cc, catj_context_model.cc and session.cc combination. See docs/benchmarks/history-evaluation.md.');
  if (version === optimized6384 || version === wordMemory || version === documentAwareWords ||
      version === efficiencyMode || version === verifiedCommands) {
    version = {...version, ...rustRelease(read(path.join(src, 'version.bzl')))};
  }
  const expected = {
    'win32/catj/input_history.cc':version.history,
    'session/session_handler.cc':version.handler ?? '7eef655c44a2915b4a90579a03af2073891cff85c1277f5e15bae172b126936c',
    'engine/catj_reranker.cc':version.reranker ?? '560ce09656e340ddf4552ad1b5de7db2e7b19cc281f661d5d2ddcea7d1dc99d2',
  };
  for (const [file, digest] of Object.entries(expected)) {
    if (hash(file) !== digest) throw Error('Unexpected staged source: ' + file);
  }
  const b = fs.readFileSync(path.join(src, 'catj/catj-model.bin'));
  const dictionary = b.subarray(16,80).toString('latin1');
  const layoutOk = (b.length===1072752 && b.readUInt32LE(8)===1) ||
                   (b.length===1082224 && b.readUInt32LE(8)===2);
  if (b.subarray(0,8).toString('latin1') !== 'CATJINT8' ||
      !layoutOk || b.readUInt32LE(12)!==0x00110000 || !/^[0-9a-f]{64}$/.test(dictionary) || b[80] !== 3)
    throw Error('A CATJINT8 model trained for BOTH prediction and conversion is required.');
  // The compiler and build path can affect .lib bytes. Record the actual
  // linked artifact and ensure the private copy is identical.
  const core = version.tag.endsWith('-rust') ? sha(fs.readFileSync(path.join(src, 'catj/catj_core.lib'))) : null;
  return {version, model:sha(b), dictionary, core};
}

export function once(source, marker, replacement) {
  const pieces = source.split(marker);
  if (pieces.length !== 2) throw Error('Expected one exact anchor: ' + marker);
  return pieces[0] + replacement + pieces[1];
}
const hook = '#include "engine/catj_bench_trace.h"\n';
function observeEngine(s) {
  const after = (a, b) => { s = once(s, a, a + '\n' + b); };
  after('const commands::Context* snapshot = preferences.catj_context;',
    '  auto& observed = ::catj_bench::event;\n' +
    '  ++observed.entries;\n' +
    '  observed.prediction = mode == catj::Mode::kPrediction;\n' +
    '  observed.segments = segments_.conversion_segments_size();\n' +
    '  if (observed.segments) observed.candidates = segments_.conversion_segment(0).candidates_size();');
  after('catj_context_model_ && catj_context_model_->Trained(mode);',
    '    observed.normal = true;\n    observed.model = model_ready;');
  after('const std::unique_lock lock(scoring_mutex, std::try_to_lock);',
    '      observed.busy = !lock.owns_lock();');
  after('is_conversion && segments_.conversion_segments_size() > 1;',
    '        observed.has_text = has_document_text || use_composition;\n' +
    '        observed.used_bytes = history_bytes;\n' +
    '        observed.budget_us = std::chrono::duration_cast<std::chrono::microseconds>(deadline - started).count();\n' +
    '        observed.prepared = static_cast<bool>(history_context);');
  after('deadline, &compared_segment);',
    '          observed.compared = compared_segment.has_value();\n' +
    '          observed.promoted = promoted;');
  return hook + s;
}
function observeReranker(s) {
  // Mark the result of the actual gate. Do not read the clock a second time.
  if (s.includes('catj_rank_candidates(')) {
    // The new adapter shares its clock with correction matching. Instrument
    // only the candidate scoring callback as in the earlier measurements.
    s = once(s, 'CheckUntil(deadline), mode == catj::Mode::kPrediction',
      'Budget{&deadline, [](const Clock::time_point* limit) noexcept {\n' +
      '        const bool hit = Clock::now() >= *limit;\n' +
      '        if (hit) ::catj_bench::event.expired = true;\n' +
      '        return hit;\n      }}, mode == catj::Mode::kPrediction');
    s = once(s, 'return input->score(catj::CandidateFeatures{',
      'const double value = input->score(catj::CandidateFeatures{');
    return hook + '#include <cmath>\n' + once(s, '  }, index);',
      '  }, index);\n  if (!std::isfinite(value)) ::catj_bench::event.nonfinite = true;\n  return value;');
  }
  const test = 'const auto expired = [deadline] {\n    return std::chrono::steady_clock::now() >= deadline;';
  s = once(s, test, 'const auto expired = [deadline] {\n' +
    '    const bool hit = std::chrono::steady_clock::now() >= deadline;\n' +
    '    if (hit) ::catj_bench::event.expired = true;\n    return hit;');
  return hook + once(s, 'if (!std::isfinite(value)) {',
    'if (!std::isfinite(value)) {\n        ::catj_bench::event.nonfinite = true;');
}
function observeSession(s) {
  if (s.includes('return history->ScoringSnapshot();')) {
    return hook + once(s, 'return history->ScoringSnapshot();',
      'auto snapshot = history->ScoringSnapshot();\n  ++::catj_bench::event.snapshots;\n' +
      '  ::catj_bench::event.bytes = snapshot ? snapshot->original_size() : 0;\n  return snapshot;');
  }
  return hook + once(s, 'return history->Snapshot();',
    'auto snapshot = history->Snapshot();\n  ++::catj_bench::event.snapshots;\n' +
    '  ::catj_bench::event.bytes = snapshot.size();\n  return snapshot;');
}

function dependency(text, name, target) {
  const a = '    name = "' + name + '",';
  const i = text.indexOf(a), j = text.indexOf('\n)', i);
  if (i < 0 || j < 0) throw Error('Missing Bazel target ' + name);
  const rule = text.slice(i, j);
  return once(text, rule, once(rule, '    deps = [', '    deps = [\n        "' + target + '",'));
}

function instrument(src, {version, model, dictionary, core}) {
  const edit = (file, func) => {
    const p = path.join(src, file);
    fs.writeFileSync(p, func(read(p)));
  };
  edit('session/session.cc', observeSession);
  edit('engine/engine_converter.cc', observeEngine);
  edit('engine/catj_reranker.cc', observeReranker);
  edit('engine/BUILD.bazel', text => {
    for (const name of ['engine_converter','catj_reranker'])
      text = dependency(text, name, ':catj_bench_trace');
    return text + '\nmozc_cc_library(\n    name = "catj_bench_trace",\n' +
      '    hdrs = ["catj_bench_trace.h"],\n    visibility = ["//session:__pkg__"],\n)\n';
  });
  edit('session/BUILD.bazel', text => dependency(text, 'session', '//engine:catj_bench_trace') +
       '\n' + read(path.join(home, 'benchmark.bazel.txt')));
  for (const file of ['engine/catj_bench_trace.h','session/catj_bench_results.h','session/catj_bench_html.h','session/catj_history_bench.cc']) {
    writeNew(path.join(src, file), read(path.join(home,'native',file)));
  }
  writeNew(path.join(src,'session/catj_bench_build.h'),
    '#pragma once\nnamespace catj_bench {\n' +
    'inline constexpr char kRef[] = "' + version.ref +
    ([documentAwareWords.session, efficiencyMode.session, verifiedCommands.session].includes(version.session) ? ' session.cc@' + version.session : '') +
    (core ? ' catj_core.lib@' + core : '') + '";\n' +
    'inline constexpr char kModel[] = "' + model + '";\n' +
    'inline constexpr char kDictionary[] = "' + dictionary + '";\n}\n');
}

export function prepare(checkout, parent) {
  const original = fs.realpathSync(path.join(checkout,'src'));
  const root = fs.realpathSync(parent);
  const rel = path.relative(fs.realpathSync(checkout),root);
  if (!rel || !(rel.startsWith('..' + path.sep) || rel === '..' || path.isAbsolute(rel)))
    throw Error('Choose a work root outside the source tree.');
  const match = inspect(original);
  const work = fs.mkdtempSync(path.join(root, 'cjb-'));
  console.log('Private build directory:', work);
  const src = path.join(work, 'src');
  // Copy regular files, never hard-link writable files back into a user tree.
  fs.cpSync(original, src, {recursive:true, filter:p => {
    const name = path.basename(p);
    if (name === '.git' || (path.dirname(p) === original && name.startsWith('bazel-'))) return false;
    if (fs.lstatSync(p).isSymbolicLink()) throw Error('Use a plain, non-junction source tree: ' + p);
    return true;
  }});
  for (const file of ['.bazelversion','.bazeliskrc']) {
    const p = path.join(checkout,file);
    if (fs.existsSync(p)) fs.copyFileSync(p, path.join(work,file));
  }
  const check = inspect(src);
  if (!isDeepStrictEqual(check, match))
    throw Error('Source changed during copy.');
  instrument(src, match);
  return {src, work, ...match};
}

function main(argv) {
  const [checkout,...opts] = argv;
  let parent, jobs = '2', prepareOnly = false;
  if (!checkout || checkout.startsWith('-')) throw Error('node build.mjs <staged-mozc-root> [--jobs=2] [--work-root=C:\\b] [--prepare-only]');
  for (const opt of opts) {
    if (opt === '--prepare-only') prepareOnly = true;
    else if (/^--jobs=([1-9]|[1-5][0-9]|6[0-4])$/.test(opt)) jobs = opt.slice(7);
    else if (opt.startsWith('--work-root=') && opt.length > 12) parent = opt.slice(12);
    else throw Error('Unknown option: ' + opt);
  }
  if (!prepareOnly && process.platform !== 'win32') throw Error('Build on Windows x64. For source verification use --prepare-only.');
  const pkg = prepare(checkout, parent ?? path.dirname(path.resolve(checkout)));
  const {src,work,version,dictionary} = pkg;
  console.log('Matched CatJapaneseInput', version.ref);
  if (prepareOnly) return;
  // Both bazelisk.exe and the npm bazelisk.cmd shim work. Only fixed strings
  // and a validated integer go through cmd. All paths are passed as cwd or fs.
  const bazel = (action, args, capture=false) => execFileSync('cmd.exe',
    ['/d','/c','bazelisk','--nowindows_enable_symlinks',action,
     '--config=release_build','--platforms=//:windows-x86_64',...args],
    {cwd:src, encoding:'utf8',stdio:capture ? ['ignore','pipe','inherit'] : 'inherit'});
  // Use the product's release optimization for UTF-8 normalization as well.
  bazel('build',['--jobs='+jobs,'//session:catj_history_bench','//data_manager/oss:mozc.data']);
  const bin = bazel('info',['bazel-bin'],true).trim().split(/\r?\n/).at(-1);
  if (!path.isAbsolute(bin)) throw Error('Could not resolve bazel-bin.');
  const actual = sha(fs.readFileSync(path.join(bin,'data_manager/oss/mozc.data')));
  if (actual !== dictionary) throw Error('Wrong dictionary SHA-256: ' + actual + '. Rebuild your model.');
  const dest = path.join(work, 'CatjHistoryBench-' + version.tag + '.exe');
  fs.copyFileSync(path.join(bin,'session/catj_history_bench.exe'),dest,fs.constants.COPYFILE_EXCL);
  console.log('Benchmark ready:', dest);
}
if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  try { main(process.argv.slice(2)); }
  catch (e) { console.error(e.message); process.exitCode = 1; }
}
