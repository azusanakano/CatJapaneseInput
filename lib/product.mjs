import { extractCaretContext } from './context.mjs';
import { historyLines, modelContextLines } from './model-features.mjs';

const historyLimit = 32 * 1024;
const hasText = lines => lines.some(line => line.state === 'text');

function retainedHistory(text = '') {
  if (!text) return '';
  // Apply the storage limit to the original UTF-8 bytes before NFC.
  const bytes = Buffer.from(text);
  let start = Math.max(0, bytes.length - historyLimit);
  while ((bytes[start] & 0xc0) === 0x80) start++;
  const retained = bytes.toString('utf8', start);
  // A single mark or precomposed starter can contribute several NFD marks.
  const excessive = /\p{M}{65}/u;
  if (excessive.test(retained) || excessive.test(retained.normalize('NFD'))) return '';
  return retained.normalize('NFC');
}

/** Choose the same text source for training and fixed-candidate product evaluation. */
export function productContext(sample, lineCount, useModel = true) {
  const caret = sample.mode === 'conversion' ? extractCaretContext(sample) : [];
  // Even a caret slot unsupported by a v1 model blocks the history fallback.
  const history = hasText(caret) ? '' : retainedHistory(sample.inputHistory);
  let prepared;
  const contexts = new Map();
  return segmentIndex => {
    if (contexts.has(segmentIndex)) return contexts.get(segmentIndex);
    const live = modelContextLines(sample, segmentIndex, caret, lineCount);
    let context;
    if (hasText(live)) {
      context = { lines: live, history: '' };
    } else {
      if (useModel && history) prepared ??= historyLines(history, lineCount);
      context = { lines: prepared && hasText(prepared) ? prepared : null, history };
    }
    contexts.set(segmentIndex, context);
    return context;
  };
}

export function productScoring(sample, model) {
  const ready = Boolean(model) && (model.score.supportsMode?.(sample.mode) ?? true);
  const count = ready ? model.score.contextLineCount ?? model.contextLineCount ?? 7 : 7;
  const context = productContext(sample, count, ready);
  return {
    minLead: 0.15, minGain: 0.15,
    score(input) {
      const { lines, history } = context(input.segmentIndex);
      const canScore = ready && lines !== null;
      if (!canScore && !history) return NaN;
      const score = canScore ? model.score(input, lines, { prepared: true }) : 0;
      const match = history.includes(input.candidate.value.normalize('NFC'));
      return match ? score + (canScore ? 0.25 : 1) : score;
    },
  };
}
