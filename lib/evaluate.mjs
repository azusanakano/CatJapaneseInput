import { candidateSpan, isPartialCandidate } from './candidate.mjs';
import { extractCaretContext, extractContext } from './context.mjs';
import { sampleLabels, segmentLabels } from './labels.mjs';
import { modelContextLines } from './model-features.mjs';
import { productScoring } from './product.mjs';
import { prepareRanking } from './ranking.mjs';

function canCommit(segments, index, next, rank, isPrediction) {
  const segment = segments[index];
  const candidate = segment.candidates[rank];
  if (segment.fixed && rank !== 0) return false;
  for (let i = index + 1; i < next; i++) {
    if (segments[i].fixed) return false;
  }
  return !isPartialCandidate(candidate) && !candidate.attributes?.includes('COMMAND_CANDIDATE') &&
    (!isPrediction || candidate.consumption === 'full');
}

// suffixes[index].get(offset) is the fewest Down and Right keys for the
// remaining text. A spanning candidate skips all lists it covers, even empty ones.
function correctionCost(segments, target, mode) {
  const suffixes = new Array(segments.length + 1);
  suffixes[segments.length] = new Map([[target.length, 0]]);
  for (let index = segments.length - 1; index >= 0; index--) {
    const prefixes = new Map();
    for (const [rank, candidate] of segments[index].candidates.entries()) {
      const next = index + candidateSpan(candidate);
      if (next > segments.length) continue;
      if (mode !== 'display' && !canCommit(segments, index, next, rank, mode === 'prediction')) continue;
      const { value } = candidate;
      for (const [end, suffixCost] of suffixes[next]) {
        if (!target.endsWith(value, end)) continue;
        const start = end - value.length;
        // Right advances one logical segment, only if a later choice needs Down.
        const cost = rank + (suffixCost ? suffixCost + 1 : 0);
        if (cost < (prefixes.get(start) ?? Infinity)) prefixes.set(start, cost);
      }
    }
    suffixes[index] = prefixes;
  }
  return (suffixes[0].get(0) ?? Infinity) + 1; // Enter
}

/** Measure a validated candidate order without ranking it again. */
export function assessCandidates(segments, accepted, mode, operationLimit) {
  let cost = Infinity;
  for (const target of accepted) {
    cost = Math.min(cost, correctionCost(segments, target, mode));
    if (cost === 1) break;
  }
  return {
    firstCorrect: cost === 1,
    topThreeCorrect: mode === 'prediction' && cost <= 3, // One list, at most two Downs and Enter.
    reachable: Number.isFinite(cost),
    completed: cost <= operationLimit,
    operations: Math.min(cost, operationLimit),
  };
}

function methodTotals() {
  return {
    firstCorrect: 0, topThreeCorrect: 0, completed: 0, totalOperations: 0,
    promoted: 0, correctedFirst: 0, harmedFirst: 0,
  };
}

function addResult(totals, result, baseline, promoted) {
  totals.firstCorrect += Number(result.firstCorrect);
  totals.topThreeCorrect += Number(result.topThreeCorrect);
  totals.completed += Number(result.completed);
  totals.totalOperations += result.operations;
  if (totals.promoted !== undefined) totals.promoted += Number(promoted);
  totals.correctedFirst += Number(!baseline.firstCorrect && result.firstCorrect);
  totals.harmedFirst += Number(baseline.firstCorrect && !result.firstCorrect);
}

function recordOracle(totals, ranking, baseline, assessView) {
  // A correct first choice needs only Enter and already maximizes every metric.
  if (baseline.firstCorrect) return addResult(totals, baseline, baseline, false);
  const best = { ...baseline };
  for (const segments of ranking.alternatives()) {
    const alternative = assessView(segments);
    if (alternative.firstCorrect) return addResult(totals, alternative, baseline, false);
    best.topThreeCorrect ||= alternative.topThreeCorrect;
    best.completed ||= alternative.completed;
    best.operations = Math.min(best.operations, alternative.operations);
  }
  addResult(totals, best, baseline, false);
}

function modeTotals(model, product) {
  const { promoted, ...oracle } = methodTotals();
  return {
    cases: 0, noCandidateList: 0, converterNoResult: 0,
    allCandidateReachable: 0, displayedTargetReachable: 0, scoringGroups: 0, scoringGroupsWithGold: 0,
    reachableScoringGroups: 0,
    baseline: methodTotals(), currentLine: methodTotals(), threeLines: methodTotals(),
    ...(product && { product: methodTotals() }),
    oracle,
    ...(model && {
      modelCurrentLine: methodTotals(), modelThreeLines: methodTotals(),
      modelFieldContext: methodTotals(), modelVisibleContext: methodTotals(),
    }),
  };
}

function recurrenceScore({ candidate }, lines) {
  const surface = candidate.value.normalize('NFC');
  return lines.reduce((hits, line) =>
    hits + Number(line.state === 'text' && line.text.includes(surface)), 0);
}

function recordCase(report, sample, model) {
  const ranking = prepareRanking(sample);
  const totals = report[sample.mode];
  const labels = sampleLabels(sample);
  const { acceptedTexts, targets } = labels;
  const accepted = new Set([...acceptedTexts, ...targets.map(target => target.join(''))]);
  const assessView = segments => assessCandidates(segments, accepted, sample.mode, report.operationLimit);
  const baseline = assessView(sample.segments);
  totals.cases++;
  totals.noCandidateList += Number(!sample.segments.every(segment => segment.candidates.length));
  totals.converterNoResult += Number(sample.candidateStatus === 'no-result');
  totals.allCandidateReachable += Number(baseline.reachable);
  const displayedReachable = baseline.reachable ||
    [...accepted].some(target => Number.isFinite(correctionCost(sample.segments, target, 'display')));
  totals.displayedTargetReachable += Number(displayedReachable);
  const { groups } = ranking;
  totals.scoringGroups += groups.length;
  for (const { segmentIndex, candidateIndices } of groups) {
    const gold = segmentLabels(labels, sample.mode, segmentIndex);
    if (!gold.size) continue;
    totals.scoringGroupsWithGold++;
    if (candidateIndices.some(index => gold.has(sample.segments[segmentIndex].candidates[index].value))) {
      totals.reachableScoringGroups++;
    }
  }
  addResult(totals.baseline, baseline, baseline, false);
  function compare(name, options) {
    const ranked = ranking.rank(options);
    const result = ranked.promotion ? assessView(ranked.segments) : baseline;
    addResult(totals[name], result, baseline, Boolean(ranked.promotion));
  }
  compareDiagnostics(sample, model, compare);
  if (totals.product) compare('product', productScoring(sample, model));
  recordOracle(totals.oracle, ranking, baseline, assessView);
}

function compareDiagnostics(sample, model, compare) {
  const context = extractContext(sample.context ?? null, { leftClipped: sample.leftClipped ?? false });
  const current = [...extractContext(null).slice(0, 2), context[2]];
  for (const [name, lines] of [['currentLine', current], ['threeLines', context]]) {
    compare(name, { score: input => recurrenceScore(input, lines) });
  }
  if (model) {
    if (sample.provenance?.dictionarySha256 !== model.dictionarySha256) {
      throw new Error('capture and model dictionary hashes differ or capture hash is missing');
    }
    const caret = extractCaretContext(sample);
    const count = model.score.contextLineCount ?? model.contextLineCount;
    for (const [name, lines] of [
      ['modelCurrentLine', current], ['modelThreeLines', context],
      ['modelFieldContext', caret.slice(0, 5)], ['modelVisibleContext', caret],
    ]) {
      const supported = lines.slice(0, count);
      const hasDocumentText = supported.some(line => line.state === 'text');
      compare(name, {
        ...model.thresholds?.[sample.mode],
        score: input => {
          if (sample.mode === 'conversion' && !hasDocumentText &&
              !modelContextLines(sample, input.segmentIndex, supported, count)
                .some(line => line.state === 'text')) {
            return NaN;
          }
          return model.score(input, supported);
        },
      });
    }
  }
}

export function evaluateCases(samples, { operationLimit = 40, model, product = false } = {}) {
  if (!Number.isSafeInteger(operationLimit) || operationLimit < 1) {
    throw new RangeError('operationLimit must be a positive safe integer');
  }
  if (model && (typeof model.score !== 'function' || typeof model.dictionarySha256 !== 'string' ||
      !/^[0-9a-f]{64}$/u.test(model.dictionarySha256))) {
    throw new TypeError('model must supply a scorer and a dictionary SHA-256 digest');
  }
  const totals = { operationLimit, conversion: modeTotals(model, product), prediction: modeTotals(model, product) };
  for (const sample of samples) recordCase(totals, sample, model);
  return totals;
}
