import { isSingleSegmentCandidate } from '../../../lib/candidate.mjs';
import { normalizeReading } from '../../../lib/context.mjs';
import { evaluateCases } from '../../../lib/evaluate.mjs';
import { productScoring } from '../../../lib/product.mjs';
import { rankCase } from '../../../lib/ranking.mjs';

function check(ok, message) {
  if (!ok) throw new TypeError(message);
}

function text(value, name) {
  check(typeof value === 'string' && value.length && value.isWellFormed() && !/\p{Cc}/u.test(value),
    `${name} must be non-empty text without control characters`);
  return value;
}

function fields(obj, allowed) {
  check(obj && typeof obj === 'object' && !Array.isArray(obj), 'expected an object');
  for (const name of Object.keys(obj)) check(allowed.includes(name), 'unexpected field ' + name);
}

const frameFields = ['left', 'right', 'candidates', 'fixed', 'inputHistory'];
const nfc = value => value.normalize('NFC');

function neighbor(pair) {
  if (pair === undefined) return [];
  check(Array.isArray(pair) && pair.length === 2, 'expected [reading, surface] for neighbor');
  const reading = text(pair[0], 'neighbor reading');
  check(Buffer.byteLength(reading) <= 96 && Buffer.byteLength(normalizeReading(reading)) <= 72,
    'neighbor exceeds the supported reading length');
  return [{ reading, candidates: [{ id: 0, reading, value: text(pair[1], 'neighbor surface') }] }];
}

function frame(profile, row) {
  const { reading } = profile;
  const values = row.candidates === undefined ? profile.candidates : row.candidates;
  check(Array.isArray(values) && values.length && values.length <= 4096, 'expected 1..4096 candidates');
  const candidates = values.map((entry, id) => {
    const c = typeof entry === 'string' ? { value: entry } : entry;
    fields(c, ['value', 'reading', 'kind', 'attributes', 'convertedSegmentCount', 'consumption']);
    return { ...c, id, reading: text(c.reading === undefined ? reading : c.reading, 'candidate reading'),
      value: text(c.value, 'candidate value') };
  });
  check(new Set(candidates.map(c => nfc(c.value))).size === candidates.length, 'duplicate candidate surface after NFC');
  const left = neighbor(row.left);
  const right = neighbor(row.right);
  const sample = {
    mode: 'conversion', inputHistory: row.inputHistory,
    segments: [...left, { reading, candidates, fixed: row.fixed }, ...right],
  };
  // Apply the ordinary --product policy exactly once. Freeze its result and
  // the supplied inputHistory across both arms. No target is passed to scoring.
  const { segments } = rankCase(sample, productScoring(sample));
  return {
    segments, focus: left.length,
    left: normalizeReading(left[0]?.reading ?? ''), right: normalizeReading(right[0]?.reading ?? ''),
    // For classification only. History text is not sent to the native matcher or the report.
    leftText: nfc(row.left?.[1] ?? ''), rightText: nfc(row.right?.[1] ?? ''),
    history: nfc(row.inputHistory ?? ''),
  };
}

function classify(train, probe) {
  const sameReadings = train.left === probe.left && train.right === probe.right;
  const sameTarget = nfc(probe.target) === nfc(train.choice);
  if (sameReadings && train.leftText === probe.leftText && train.rightText === probe.rightText &&
      train.history === probe.history) {
    check(sameTarget, 'identical neighboring readings, surfaces and history need the training target');
    return 'repeat';
  }
  if (sameTarget) return 'transfer';
  if (sameReadings) return 'sameReadings';
  // Describe the control stratum only. The native matcher decides whether to swap.
  const suffix = train.left.slice(-3);
  const prefix = train.right.slice(0, 3);
  const kana = /^[\u3041-\u3096]{3}$/u;
  return (kana.test(suffix) && probe.left.endsWith(suffix)) ||
    (kana.test(prefix) && probe.right.startsWith(prefix)) ? 'overlap' : 'distinct';
}

export function prepareProfiles(rows) {
  const ids = new Set();
  return rows.map(({ line, sample }) => {
    try {
      fields(sample, ['id', 'reading', 'candidates', 'train', 'probes']);
      const { id, reading, train: action, probes } = sample;
      text(id, 'id');
      check(!ids.has(id), 'duplicate profile id');
      ids.add(id);
      text(reading, 'reading');
      fields(action, [...frameFields, 'method', 'choice', 'confirmed']);
      check(['select', 'retype'].includes(action.method), 'expected select or retype');
      const { confirmed = true } = action;
      const train = { ...frame(sample, action), method: action.method,
        choice: text(action.choice, 'choice'), confirmed };
      check(typeof train.confirmed === 'boolean', 'confirmed must be boolean');
      const { candidates } = train.segments[train.focus];
      const head = candidates[0];
      check(nfc(head.value) !== nfc(train.choice), 'training must change the first candidate');
      if (train.method === 'select') {
        const selected = candidates.find(c => nfc(c.value) === nfc(train.choice));
        check(selected, 'selected surface absent from training candidates');
        // Preserve the candidate's actual byte length for the native eligibility checks.
        train.choice = selected.value;
      } else {
        check(isSingleSegmentCandidate(head) && !head.attributes?.includes('COMMAND_CANDIDATE') &&
          Buffer.byteLength(head.reading) <= 96 && normalizeReading(head.reading) === normalizeReading(reading),
          'retype requires a complete single-segment text candidate with the same reading');
      }
      check(Buffer.byteLength(train.choice) <= 96 && train.segments.every(s =>
        Buffer.byteLength(s.reading) <= 96 && Buffer.byteLength(s.candidates[0].value) <= 96),
        'training fields exceed 96 bytes');
      check(Array.isArray(probes) && probes.length, 'at least one probe required');
      return { id, reading, train, probes: probes.map(row => {
        fields(row, [...frameFields, 'target']);
        const probe = { ...frame(sample, row), target: text(row.target, 'target') };
        return { ...probe, group: classify(train, probe) };
      }) };
    } catch (error) {
      throw new TypeError(`line ${line}: ${error.message}`);
    }
  });
}

function measure({ segments, focus, target }, order, operationLimit) {
  const segment = segments[focus];
  // Normalize a scoring copy only. Native ranking receives the unmodified input.
  const candidates = order.map(slot => {
    const c = segment.candidates[slot];
    return { ...c, value: nfc(c.value) };
  });
  const expected = nfc(target);
  const ranked = segments.with(focus, { ...segment, candidates });
  const gold = ranked.map((s, i) => i === focus ? expected : s.candidates[0].value);
  // baseline on the supplied order reuses the existing full-text checks,
  // Down/Right/Enter policy and failure cap without reapplying --product.
  const result = evaluateCases([{ mode: 'conversion', segments: ranked, targets: [gold] }],
    { operationLimit }).conversion.baseline;
  const slot = candidates.findIndex((c, i) => c.value === expected && (!segment.fixed || i === 0) &&
    isSingleSegmentCandidate(c) && !c.attributes?.includes('COMMAND_CANDIDATE'));
  return {
    first: segment.candidates[order[0]].value, correct: !!result.firstCorrect, rank: slot < 0 ? null : slot + 1,
    operations: result.totalOperations, completed: !!result.completed,
  };
}

const ratio = (n, d) => d ? n / d : null;
const diff = (a, b) => a === null || b === null ? null : b - a;

function tally(cases, phase) {
  const rows = cases.map(row => row[phase]);
  const firstCorrect = rows.filter(r => r.correct).length;
  const ranked = rows.filter(r => r.rank !== null);
  const operations = rows.reduce((sum, r) => sum + r.operations, 0);
  return {
    firstCorrect, accuracy: ratio(firstCorrect, rows.length),
    ranked: ranked.length, missing: rows.length - ranked.length,
    meanRank: ratio(ranked.reduce((sum, r) => sum + r.rank, 0), ranked.length),
    operations, meanOperations: ratio(operations, rows.length),
    unfinished: rows.filter(r => !r.completed).length,
  };
}

export function summarize(cases) {
  const before = tally(cases, 'before');
  const after = tally(cases, 'after');
  return {
    cases: cases.length, before, after,
    delta: {
      accuracy: diff(before.accuracy, after.accuracy), meanRank: diff(before.meanRank, after.meanRank),
      operations: after.operations - before.operations,
    },
    fixed: cases.filter(r => !r.before.correct && r.after.correct).length,
    harmed: cases.filter(r => r.before.correct && !r.after.correct).length,
  };
}

export function controls(cases) {
  const report = summarize(cases);
  const learned = cases.filter(r => r.learned);
  const eligible = learned.filter(r => r.before.correct);
  const harmedIds = eligible.filter(r => !r.after.correct).map(r => r.id);
  for (const phase of ['before', 'after']) {
    report[phase].wrongChoice = cases.filter(r => nfc(r[phase].first) === nfc(r.choice)).length;
    report[phase].wrongChoiceRate = ratio(report[phase].wrongChoice, cases.length);
  }
  return { ...report, unlearned: cases.length - learned.length, eligible: eligible.length,
    mislearningRate: ratio(harmedIds.length, eligible.length), harmedIds };
}

export function evaluateProfiles(profiles, replay, operationLimit = 40) {
  check(Number.isSafeInteger(operationLimit) && operationLimit >= 1, 'invalid operation limit');
  const training = [];
  const cases = [];
  for (const profile of profiles) {
    const { id, reading, train, probes } = profile;
    const { entries, orders } = replay(profile);
    training.push({ id, reading, method: train.method, confirmed: train.confirmed,
      rejected: train.segments[train.focus].candidates[0].value, choice: train.choice, entries });
    for (const [index, probe] of probes.entries()) {
      const { before, after } = orders[index];
      const targetText = probe.segments.map((s, i) =>
        i === probe.focus ? probe.target : s.candidates[0].value).join('');
      cases.push({
        id: `${id}/${index + 1}`, method: train.method, group: probe.group, learned: entries === 1,
        reading, left: probe.left, right: probe.right, choice: train.choice, target: probe.target, targetText,
        before: measure(probe, before, operationLimit), after: measure(probe, after, operationLimit),
      });
    }
  }
  const group = name => cases.filter(row => row.group === name);
  const different = cases.filter(row => ['distinct', 'overlap', 'sameReadings'].includes(row.group));
  return {
    scope: 'synthetic fixed conversion candidates, product scoring without model + native correction, no deadline',
    operationLimit, profileCount: profiles.length, learnedProfiles: training.filter(t => t.entries).length,
    all: summarize(cases), repeat: summarize(group('repeat')), transfer: summarize(group('transfer')),
    sameReadings: controls(group('sameReadings')),
    controls: controls(different), distinct: controls(group('distinct')), overlap: controls(group('overlap')),
    byMethod: Object.fromEntries(['select', 'retype'].map(method => [method, {
      all: summarize(cases.filter(r => r.method === method)),
      controls: controls(different.filter(r => r.method === method)),
    }])),
    training, cases,
  };
}
