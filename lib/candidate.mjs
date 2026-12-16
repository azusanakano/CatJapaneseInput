import { normalizeReading } from './context.mjs';

const protectedAttributes = new Set([
  'USER_DICTIONARY', 'NO_MODIFICATION', 'COMMAND_CANDIDATE',
  'SPELLING_CORRECTION', 'TYPING_CORRECTION',
]);

/** An omitted or normal kind cannot override a candidate's protection attributes. */
export function isProtectedCandidate(candidate) {
  return candidate.kind === 'protected' ||
    candidate.attributes?.some(attribute => protectedAttributes.has(attribute)) === true;
}

// Mozc treats an unset or zero converted_segment_count as a single segment.
export function candidateSpan(candidate) {
  return candidate.convertedSegmentCount || 1;
}

export function isPartialCandidate(candidate) {
  return candidate.consumption === 'partial' ||
    candidate.attributes?.includes('PARTIALLY_KEY_CONSUMED') === true;
}

export function isSingleSegmentCandidate(candidate) {
  return candidateSpan(candidate) === 1 && !isPartialCandidate(candidate);
}

function fitsFeature(text) {
  return text.length <= 128 || (text.length <= 256 && [...text].length <= 128);
}

export function boundedFeature(text) {
  if (!text || !fitsFeature(text) || !text.isWellFormed()) return '';
  const normalized = normalizeReading(text);
  return fitsFeature(normalized) ? normalized : '';
}
