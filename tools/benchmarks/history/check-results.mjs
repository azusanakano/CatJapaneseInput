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
  const [first,...lines] = read(dir,file).trimEnd().split(/\r?\n/);
  const header = first.split(',');
  assert.equal(header.length,new Set(header).size,'duplicate column');
  return lines.map((line,i)=>{
    const fields=line.split(',');
    assert.equal(fields.length,header.length,file+' row '+(i+2));
    return Object.fromEntries(header.map((key,j)=>[key,fields[j]]));
  });
}
export function check(dir) {
  const raw=csv(dir,'samples.csv'), stats=csv(dir,'summary.csv');
  const env=read(dir,'environment.txt');
  const n=Number(env.match(/N\/cell = (\d+)/)?.[1]);
  const cycles=Number(env.match(/cycles\/block = (\d+)/)?.[1]);
  const rounds=Number(env.match(/rounds = (\d+)/)?.[1]);
  assert.ok(n>0 && rounds*cycles*4===n && raw.length===n*8 && stats.length===8,'incomplete run');
  const observed=new Set();
  for(const [i,row] of raw.entries()) {
    // Reject empty numbers before JS can coerce them to zero.
    for (const key of counters) assert.match(row[key],/^\d+$/, 'sample '+(i+1)+' '+key);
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
    } else assert.equal(row.mode,'prediction');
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
      assert.ok(s && +s.n===n && rows.length===n);
      assert.ok(rows.some(row=>row.entered==='1'),'no scoring path observed');
      const values=rows.map(x=>+x.response_ns/1e6).sort((a,b)=>a-b);
      const q=p=>values[Math.ceil(n*p/100)-1];
      if (k===0) base=q(95);
      const eq=(key,x)=>assert.ok(s[key]!=='' && Math.abs(+s[key]-x)<0.000001,mode+' '+k+' KiB '+key);
      for (const p of [50,95,99]) eq('p'+p+'_ms',q(p));
      eq('max_ms',q(100));
      eq('mean_ms',values.reduce((a,b)=>a+b,0)/n);
      eq('delta_p95_ms_vs_0',q(95)-base);
      eq('nominal_budget_ms',2+k*6/32);
      for(const reason of reasons) eq(reason+'_n',rows.filter(x=>x.reason===reason).length);
      eq('promoted_n',rows.filter(x=>x.promoted==='1').length);
      eq('fallback_n',n-s.ai_n);
      for(const kind of ['ai','deadline','fallback','promoted']) eq(kind+'_pct',100*s[kind+'_n']/n);
      eq('technical_fallback_pct',100*(+s.deadline_n + +s.lock_busy_n + +s.prepare_failed_n + +s.invalid_score_n)/n);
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
