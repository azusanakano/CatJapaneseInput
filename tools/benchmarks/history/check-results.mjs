// Independent recalculation from the two ASCII CSVs. No package dependencies.
import fs from 'node:fs';
import path from 'node:path';
import assert from 'node:assert/strict';
import {fileURLToPath} from 'node:url';

const reasons = ['ai','empty_history','deadline','lock_busy','no_comparable_pair',
  'not_entered','invalid_score','prepare_failed'];
const schedule = [[0,8,32,16],[8,16,0,32],[16,32,8,0],[32,0,16,8]];
const counters = ['seq','round','position','cycle','history_kib','snapshot_bytes','used_bytes',
  'observed_budget_us','response_ns','segment_count','candidates'];
const flags = ['ai_applied','fallback','entered','model_ready','history_prepared','compared',
  'promoted','deadline_hit','lock_busy','nonfinite'];
const read = (dir,file)=>fs.readFileSync(path.join(dir,file),'utf8');
function csv(dir,file) {
  const [first,...lines] = read(dir,file).replace(/\r?\n$/, '').split(/\r?\n/);
  const header = first.split(',');
  assert.equal(header.length,new Set(header).size,'duplicate column');
  return lines.map((line,i)=>{
    const fields=line.split(',');
    assert.equal(fields.length,header.length,file+' row '+(i+2));
    return Object.fromEntries(header.map((key,j)=>[key,fields[j]]));
  });
}

function readCount(value, label) {
  assert.match(value, /^\d+$/, label);
  const n = Number(value);
  assert.ok(Number.isSafeInteger(n), label);
  return n;
}

function readPlan(env) {
  // Parse the complete line so that a warmup count cannot replace the measured cycles.
  const plans = env.split(/\r?\n/).filter(line => line.startsWith('rounds ='));
  assert.equal(plans.length, 1, 'expected one measurement plan');
  const plan = plans[0].match(/^rounds = (\d+) +cycles\/block = (\d+) +(?:warmup cycles\/block = \d+ +)?N\/cell = (\d+)$/);
  assert.ok(plan, 'invalid measurement plan');
  const [rounds, cycles, n] = plan.slice(1).map(Number);
  assert.ok(n > 0 && Number.isSafeInteger(n) && rounds * cycles * 4 === n, 'inconsistent measurement plan');
  return { rounds, cycles, n };
}

function checkSummary(s, rows, base) {
  const n = rows.length;
  const label = s.mode + ' ' + s.history_kib + ' KiB ';
  const metric = (key, value) => {
    const format = key === 'delta_p95_ms_vs_0' ? /^-?\d+(?:\.\d+)?$/ : /^\d+(?:\.\d+)?$/;
    assert.match(s[key], format, label + key);
    // The native report rounds times and percentages to six decimal places.
    assert.ok(Math.abs(Number(s[key]) - value) < 0.000001, label + key);
  };
  const values = rows.map(x => Number(x.response_ns) / 1e6).sort((a,b) => a-b);
  const q = p => values[Math.ceil(n*p/100)-1];
  for (const p of [50,95,99]) metric('p'+p+'_ms', q(p));
  metric('max_ms', q(100));
  metric('mean_ms', values.reduce((a,b) => a+b, 0) / n);
  metric('delta_p95_ms_vs_0', q(95) - (base ?? q(95)));
  metric('nominal_budget_ms', 2 + Number(s.history_kib)*6/32);

  const counts = Object.fromEntries(reasons.map(reason => [reason, 0]));
  for (const row of rows) ++counts[row.reason];
  counts.promoted = rows.filter(x => x.promoted === '1').length;
  counts.fallback = n - counts.ai;
  for (const [kind, expected] of Object.entries(counts)) {
    const key = kind + '_n';
    assert.equal(readCount(s[key], label + key), expected, label + key);
  }
  for (const kind of ['ai','deadline','fallback','promoted']) metric(kind+'_pct', 100*counts[kind]/n);
  const failures = counts.deadline + counts.lock_busy + counts.prepare_failed + counts.invalid_score;
  metric('technical_fallback_pct', 100*failures/n);
  return q(95);
}

export function check(dir) {
  const raw=csv(dir,'samples.csv'), stats=csv(dir,'summary.csv');
  const env=read(dir,'environment.txt');
  const { rounds, cycles, n } = readPlan(env);
  assert.ok(raw.length===n*8 && stats.length===8,'incomplete run');
  for (const row of stats) {
    readCount(row.history_kib, 'summary history_kib');
    assert.equal(readCount(row.n, 'summary n'), n);
  }
  const observed=new Set();
  for(const [i,row] of raw.entries()) {
    // Reject empty numbers before JS can coerce them to zero.
    for (const key of counters) readCount(row[key], 'sample '+(i+1)+' '+key);
    for (const key of flags) assert.match(row[key],/^[01]$/, 'sample '+(i+1)+' '+key);
    const k=+row.history_kib;
    assert.equal(+row.seq,i+1);
    assert.ok(['prediction','conversion'].includes(row.mode));
    assert.ok(['kaitou','hashi','ame','kami'].includes(row.case));
    assert.ok(+row.round>=1 && +row.round<=rounds && +row.cycle>=1 && +row.cycle<=cycles);
    assert.equal(schedule[(+row.round-1)%4][+row.position-1],k);
    const id=[row.mode,k,+row.round,+row.cycle,row.case].join('/');
    assert.ok(!observed.has(id),'duplicate '+id);
    observed.add(id);
    assert.equal(+row.snapshot_bytes,1024*k);
    const entered = +row.entered===1;
    const skipped = entered && !+row.lock_busy && row.mode==='prediction' &&
      k>0 && +row.candidates<2 && +row.used_bytes===0;
    if (entered) {
      assert.equal(+row.segment_count,1);
      assert.equal(+row.model_ready,1);
      if (!+row.lock_busy) {
        assert.equal(+row.used_bytes,skipped ? 0 : k*1024);
        assert.equal(+row.observed_budget_us,skipped ? 2000 : 2000+6000*k/32);
      }
    } else {
      assert.equal(row.mode,'prediction');
      for (const key of ['model_ready','lock_busy','segment_count','candidates'])
        assert.equal(+row[key],0,id+' '+key);
    }
    if (!entered || +row.lock_busy) {
      assert.equal(+row.used_bytes,0,id);
      assert.equal(+row.observed_budget_us,0,id);
    }
    if (!entered || +row.lock_busy || k===0 || skipped) {
      for (const key of ['history_prepared','compared','promoted','deadline_hit','nonfinite'])
        assert.equal(+row[key],0,id+' '+key);
    }
    if (+row.promoted) assert.ok(+row.compared && !+row.deadline_hit,id);
    const reason=!entered ? 'not_entered' : +row.lock_busy ? 'lock_busy' : k===0 ? 'empty_history'
      : skipped ? 'no_comparable_pair'
      : +row.deadline_hit ? 'deadline' : !+row.history_prepared ? 'prepare_failed'
      : +row.nonfinite ? 'invalid_score' : +row.compared ? 'ai' : 'no_comparable_pair';
    assert.equal(row.reason,reason,id);
    assert.equal(+row.ai_applied,Number(reason==='ai'),id);
    assert.equal(+row.fallback,Number(reason!=='ai'),id);
  }
  const groups=[];
  for(const mode of ['prediction','conversion']) {
    let base;
    for(const k of [0,8,16,32]) {
      const pick=x=>x.mode===mode && +x.history_kib===k;
      const rows=raw.filter(pick), s=stats.find(pick);
      assert.ok(s && rows.length===n);
      assert.ok(rows.some(row=>row.entered==='1'),'no scoring path observed');
      const p95 = checkSummary(s, rows, base);
      if (k === 0) base = p95;
      groups.push(s);
    }
  }
  return {n,groups,signature:env.split(/\r?\n/).filter(x=>/^(model |dictionary |rounds |cases |Windows |CPU |physical RAM|power at |logical CPUs)/.test(x)).join('\n')};
}
function main(args) {
  if(args.length<1 || args.length>2) throw Error('node check-results.mjs <run-A> [<run-B>]');
  const [a,b]=args.map(check);
  console.log('CSV verified. Samples per mode and size:',a.n,b?.n??'');
  if (!b) return;
  if (a.signature!==b.signature) console.warn('CAUTION: environment, workloads or model/dictionary differ. Inspect environment.txt.');
  console.log('B minus A. Time in ms, rates in percentage points.');
  console.table(a.groups.map((s,i)=>{
    const d=k=>+(+b.groups[i][k]-s[k]).toFixed(4);
    return {mode:s.mode,KiB:s.history_kib,p50:d('p50_ms'),p95:d('p95_ms'),p99:d('p99_ms'),
      AI:d('ai_pct'),fallback:d('fallback_pct'),timeout:d('deadline_pct')};
  }));
}
if(process.argv[1] && path.resolve(process.argv[1])===fileURLToPath(import.meta.url)) {
  try { main(process.argv.slice(2)); }
  catch(e) { console.error('Verification failed:',e.message); process.exitCode=1; }
}
