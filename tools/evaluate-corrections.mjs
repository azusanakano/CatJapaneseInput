import { createHash } from 'node:crypto';
import { writeFileSync } from 'node:fs';
import { parseArgs } from 'node:util';
import { readSampleFile } from './samples.mjs';
import { prepareProfiles, evaluateProfiles } from './benchmarks/correction/evaluate.mjs';
import { withProbe } from './benchmarks/correction/native.mjs';

function printSummary(report) {
  const percent = value => value === null ? '—' : (100 * value).toFixed(1) + '%';
  const rank = value => value === null ? '—' : value.toFixed(2);
  console.log('合成候補での訂正学習（学習前 → 学習後）。操作数は確定を含む試算。');
  console.log(`学習成立 ${report.learnedProfiles} / ${report.profileCount} プロファイル`);
  const groups = { 全件: 'all', 同じ文脈: 'repeat', 別文脈で同じ正解: 'transfer',
    別文脈で異なる正解: 'controls', うち隣接の読みが同一: 'sameReadings',
    うち片側の読みが類似: 'overlap', うち類似なし: 'distinct' };
  for (const [name, key] of Object.entries(groups)) {
    const { cases, before, after } = report[key];
    console.log(`${name} (${cases}件)  第一候補 ${percent(before.accuracy)} → ${percent(after.accuracy)}` +
      `  平均順位 ${rank(before.meanRank)} → ${rank(after.meanRank)}` +
      `  操作数 ${before.operations} → ${after.operations}`);
  }
  const { harmedIds, eligible, mislearningRate } = report.controls;
  console.log(`別文脈での誤学習率 ${percent(mislearningRate)}（学習成立かつ学習前に正解の${eligible}件中${harmedIds.length}件が悪化）`);
  console.log(`順位の集計対象外 ${report.all.before.missing}件 → ${report.all.after.missing}件、操作上限 ${report.operationLimit}回`);
}

async function main() {
  const { values, positionals } = parseArgs({
    options: {
      help: { type: 'boolean' },
      'operation-limit': { type: 'string', default: '40' },
      output: { type: 'string' },
    },
    allowPositionals: true,
  });
  if (values.help) {
    console.log('Usage: node tools/evaluate-corrections.mjs [profiles.jsonl] [--operation-limit 40] [--output new.json]');
    console.log('Node.js 24 (Unicode 17), Rust with Cargo, C11 and C++20. Windows: x64 Native Tools Command Prompt (cl.exe).');
    console.log('Default: bundled synthetic profiles. See docs/benchmarks/correction-evaluation.md for metrics and limits.');
    return;
  }
  if (positionals.length > 1) throw new Error('provide at most one JSONL file (see --help)');
  const limit = Number(values['operation-limit']);
  if (!Number.isSafeInteger(limit) || limit < 1) throw new Error('operation limit must be a positive integer');
  const source = positionals[0] ?? new URL('../test/fixtures/corrections.jsonl', import.meta.url);
  const { bytes, rows } = await readSampleFile(source);
  const profiles = prepareProfiles(rows);
  const result = withProbe(replay => evaluateProfiles(profiles, replay, limit));
  const report = {
    schema: 2, fixtureSha256: createHash('sha256').update(bytes).digest('hex'),
    node: process.version, unicode: process.versions.unicode, platform: process.platform, ...result,
  };
  const json = JSON.stringify(report, null, 2) + '\n';
  if (values.output === undefined) process.stdout.write(json);
  else {
    writeFileSync(values.output, json, { flag: 'wx' });
    printSummary(report);
  }
}

main().catch(error => {
  console.error(error.message);
  process.exitCode = 1;
});
