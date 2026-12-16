import { boundedFeature, isProtectedCandidate, isSingleSegmentCandidate } from './candidate.mjs';
import { joinCompositionLine } from './context.mjs';

export const bucketCount = 32_768;
export const embeddingWidth = 32;

function completeLines(lines, count) {
  const result = lines.slice(0, count);
  while (result.length < count) {
    result.push({ state: 'unavailable', text: '', readTruncated: false, retentionTruncated: false });
  }
  return result;
}

function compositionSide(segments, focus, fromEnd) {
  const step = fromEnd ? -1 : 1;
  let text = '';
  for (let distance = 1; distance <= 8; distance++) {
    const neighbor = segments[focus + step * distance];
    if (!neighbor) break;
    const head = neighbor.candidates[0];
    const useHead = head?.value && isSingleSegmentCandidate(head) &&
      !head.attributes?.includes('COMMAND_CANDIDATE');
    const piece = useHead ? head.value : neighbor.reading;
    if (!piece || Buffer.byteLength(piece) + Buffer.byteLength(text) > 512) break;
    const extended = fromEnd ? piece + text : text + piece;
    if (!boundedFeature(extended)) break;
    text = extended;
  }
  return text.normalize('NFC');
}

export function hasCompositionNeighbors(sample) {
  return sample.mode === 'conversion' && sample.segments.length > 1;
}

export function modelContextLines(sample, segmentIndex, lines, count = lines.length) {
  const merged = completeLines(lines, count);
  if (!hasCompositionNeighbors(sample)) return merged;
  const nearestLeft = 2;
  const nearestRight = 3;
  if (merged[nearestLeft]) {
    merged[nearestLeft] = joinCompositionLine(merged[nearestLeft],
      compositionSide(sample.segments, segmentIndex, true), true);
  }
  if (merged[nearestRight]) {
    merged[nearestRight] = joinCompositionLine(merged[nearestRight],
      compositionSide(sample.segments, segmentIndex, false), false);
  }
  return merged;
}

function addNgrams(counts, text) {
  const points = Array.from(text, char => char.codePointAt(0));
  for (let start = 0; start < points.length; start++) {
    let hash = 2_166_136_261;
    for (let end = start; end < Math.min(start + 3, points.length); end++) {
      hash = Math.imul(hash ^ points[end], 16_777_619);
      const bucket = hash & (bucketCount - 1);
      counts.set(bucket, 1 + (counts.get(bucket) ?? 0));
    }
  }
}

function ngrams(text, background) {
  const counts = new Map(background);
  addNgrams(counts, text);
  let total = 0;
  for (const count of counts.values()) total += count;
  return Array.from(counts, ([bucket, count]) => [bucket * embeddingWidth, count / total]);
}

// Match ContextModel::PrepareInputHistory. Older lines contribute to both
// completed-line slots, but n-grams never cross a line break.
export function historyLines(history, count) {
  const slots = [];
  const background = new Map();
  let earlierEnd = 0;
  let start = 0;
  function pushLine(end) {
    if (slots.length === 3) {
      const oldest = slots.shift();
      addNgrams(background, oldest.text);
      earlierEnd = oldest.end;
    }
    slots.push({ text: history.slice(start, end), end });
  }
  for (const match of history.matchAll(/\r\n|[\r\n\u0085\u2028\u2029]/gu)) {
    pushLine(match.index);
    start = match.index + match[0].length;
  }
  pushLine(history.length);
  const earlierText = history.slice(0, earlierEnd);
  const lines = completeLines([], 3 - slots.length);
  for (const { text } of slots) {
    const completed = lines.length < 2;
    const grams = ngrams(text, completed ? background : undefined);
    lines.push({
      state: grams.length ? 'text' : 'empty', text, grams, earlierText: completed ? earlierText : '',
      readTruncated: false, retentionTruncated: false,
    });
  }
  return completeLines(lines, count);
}

function lineNgrams(lines) {
  return lines.map(line => line.grams ?? ngrams(line.text));
}

// Share context n-grams only for the current group. Retaining all candidate
// features across epochs would keep the expanded corpus in memory.
export function trainingFeatures(sample, { segmentIndex, candidateIndices }, lines) {
  const segment = sample.segments[segmentIndex];
  const context = lineNgrams(lines);
  return candidateIndices.map(candidateIndex => candidateFeatures({
    sample, segment, segmentIndex, candidate: segment.candidates[candidateIndex], candidateIndex,
  }, lines, context));
}

export function candidateFeatures(
  { sample, segment, segmentIndex, candidate, candidateIndex }, lines, context = lineNgrams(lines),
) {
  const surface = candidate.value.normalize('NFC');
  const previous = sample.segments[segmentIndex - 1];
  const next = sample.segments[segmentIndex + 1];
  const base = segment.candidates.find(item => !isProtectedCandidate(item));
  const hasCost = candidate.cost !== undefined && base?.cost !== undefined;
  const fields = [
    boundedFeature(segment.reading), boundedFeature(candidate.reading), boundedFeature(candidate.value),
    boundedFeature(previous?.reading), boundedFeature(previous?.candidates[0]?.value),
    boundedFeature(next?.reading), boundedFeature(next?.candidates[0]?.value),
  ];
  const groups = [...context, ...fields.map(field => ngrams(field))];
  const scalars = [
    ...lines.flatMap(line => [
      Number(line.state === 'text'), Number(line.state === 'empty'),
      Number(line.readTruncated), Number(line.retentionTruncated),
      Number(line.state === 'text' && (line.text.includes(surface) || (line.earlierText ?? '').includes(surface))),
    ]),
    Number(previous?.fixed === true), Number(next?.fixed === true),
    Number(candidateIndex !== undefined), (candidateIndex ?? 0) / (8 + (candidateIndex ?? 0)),
    Number(hasCost), hasCost ? Math.tanh((candidate.cost - base.cost) / 1024) : 0,
  ];
  return { groups, scalars };
}
