import { isWellFormedText } from './context.mjs';

function isTextArray(values) {
  if (!Array.isArray(values)) return false;
  for (const value of values) {
    if (!isWellFormedText(value) || !value.length) return false;
  }
  return true;
}

export function sampleLabels({ acceptedTexts = [], targets = [], segments }) {
  if (!isTextArray(acceptedTexts)) {
    throw new TypeError('acceptedTexts must contain non-empty, well-formed strings');
  }
  if (!Array.isArray(targets)) throw new TypeError('targets must be an array');
  for (const target of targets) {
    if (!isTextArray(target) || target.length !== segments.length) {
      throw new TypeError('each target must contain one non-empty, well-formed string per segment');
    }
  }
  if (!acceptedTexts.length && !targets.length) {
    throw new TypeError('provide at least one non-empty accepted text or aligned target');
  }
  return { acceptedTexts, targets };
}

// Prediction has a single segment. A full conversion string gives no
// information about how its words align with the captured segments.
export function segmentLabels({ acceptedTexts, targets }, mode, segmentIndex) {
  const labels = new Set(targets.map(target => target[segmentIndex]));
  if (mode === 'prediction') {
    for (const text of acceptedTexts) labels.add(text);
  }
  return labels;
}
