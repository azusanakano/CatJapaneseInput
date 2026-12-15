function isTextArray(values) {
  if (!Array.isArray(values)) return false;
  for (const value of values) {
    if (typeof value !== 'string' || !value.length) return false;
  }
  return true;
}

export function sampleLabels({ acceptedTexts = [], targets = [], segments }) {
  if (!isTextArray(acceptedTexts)) {
    throw new TypeError('acceptedTexts must contain non-empty strings');
  }
  if (!Array.isArray(targets)) throw new TypeError('targets must be an array');
  for (const target of targets) {
    if (!isTextArray(target) || target.length !== segments.length) {
      throw new TypeError('each target must contain one non-empty string per segment');
    }
  }
  if (!acceptedTexts.length && !targets.length) {
    throw new TypeError('provide at least one non-empty accepted text or aligned target');
  }
  return { acceptedTexts, targets };
}
