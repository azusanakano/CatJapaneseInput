// Acquisition limits are UTF-16 units. Retention is measured in code points.
const precedingLimit = 1_024;
const followingLimit = 512;
const visibleLimit = 256;
const lineLimit = 3;
const codePointLimit = 128;
const lineBreak = /\r\n|[\n\r\u2028\u2029]/u;

// This offline implementation uses ICU. The production IME uses pinned utf8proc.
if (!/^17\.0(?:\.0)?$/.test(process.versions.unicode)) {
  throw new Error('Context preprocessing requires Node.js with Unicode 17.0 data.');
}

const graphemes = new Intl.Segmenter('en', { granularity: 'grapheme' });

// UAX #29 rev. 47 has three rules whose lookbehind can extend past both
// code points at a boundary. These prefixes supply the missing Indic linker
// context (GB9c), extended pictograph (GB11), and RI parity (GB12/13).
const prefixes = ['\u0915\u094d', '\u{1f600}', '\u{1f1e6}'];

function confirmedStart(line) {
  let boundaries = Array.from(graphemes.segment(line), ({ index }) => index).slice(1);
  for (const prefix of prefixes) {
    if (boundaries.length === 0) break;
    const withPrefix = new Set(Array.from(graphemes.segment(prefix + line),
      ({ index }) => index - prefix.length));
    boundaries = boundaries.filter(index => withPrefix.has(index));
  }
  return boundaries[0] ?? line.length;
}

function retain(line, fromEnd) {
  // UTF-16 length is an upper bound on code points. Only a potential cut
  // needs grapheme boundaries.
  if (line.length <= codePointLimit) return line;
  const clusters = Array.from(graphemes.segment(line));
  if (fromEnd) clusters.reverse();
  let remaining = codePointLimit;
  let edge = fromEnd ? line.length : 0;
  for (const { segment, index } of clusters) {
    remaining -= Array.from(segment).length;
    if (remaining < 0) break;
    edge = fromEnd ? index : index + segment.length;
  }
  return fromEnd ? line.slice(edge) : line.slice(0, edge);
}

function unavailable(readTruncated = false, retentionTruncated = false) {
  return { state: 'unavailable', text: '', readTruncated, retentionTruncated };
}

function prepareLine(line, leftClipped, rightClipped = false, fromEnd = true) {
  const readTruncated = leftClipped || rightClipped;
  if (!line.isWellFormed()) return unavailable(readTruncated);
  if (leftClipped) line = line.slice(confirmedStart(line));
  if (rightClipped) line = line.slice(0, Array.from(graphemes.segment(line)).at(-1)?.index ?? 0);
  if (readTruncated && !line) return unavailable(true);

  const retained = retain(line, fromEnd);
  const normalized = retained.normalize('NFC');
  const text = normalized === retained ? retained : retain(normalized, fromEnd);
  const retentionTruncated = retained.length < line.length || text.length < normalized.length;
  if (!text && retentionTruncated) return unavailable(readTruncated, true);
  return { state: text ? 'text' : 'empty', text, readTruncated, retentionTruncated };
}

/** Joins a composition fragment at the nearest end of an already prepared line. */
export function joinCompositionLine(line, composition, fromEnd) {
  if (!composition) return line;
  const combined = fromEnd ? line.text + composition : composition + line.text;
  const merged = prepareLine(combined, false, false, fromEnd);
  if (!merged.text) return line;
  return {
    ...merged,
    readTruncated: line.readTruncated,
    retentionTruncated: line.retentionTruncated || merged.retentionTruncated,
  };
}

/** Builds NFC features from confirmed left-of-anchor text. Null means unacquired. */
export function extractContext(text, { leftClipped = false } = {}) {
  if (text === null) return Array.from({ length: lineLimit }, () => unavailable());
  if (typeof text !== 'string' || typeof leftClipped !== 'boolean') {
    throw new TypeError('Context must be a string or null, and leftClipped must be a boolean.');
  }

  const start = Math.max(0, text.length - precedingLimit);
  const clipped = leftClipped || start > 0;
  let suffix = text.slice(start);
  const couldSplitPair = start === 0 || /^[\uD800-\uDBFF]$/.test(text[start - 1]);
  if (clipped && couldSplitPair && /^[\uDC00-\uDFFF]/.test(suffix)) {
    suffix = suffix.slice(1);
  }

  const lines = suffix.split(lineBreak);
  const first = Math.max(0, lines.length - lineLimit);
  const features = lines.slice(first).map((line, index) =>
    prepareLine(line, clipped && first + index === 0));
  const unacquired = Array.from({ length: lineLimit - features.length }, () => unavailable(clipped));
  return [...unacquired, ...features];
}

function readPrefix(text, limit, rightClipped) {
  const clipped = rightClipped || text.length > limit;
  const prefix = text.slice(0, limit);
  // A split surrogate is incomplete. A CR still confirms the end of a line.
  return { prefix: clipped ? prefix.replace(/[\uD800-\uDBFF]$/u, '') : prefix, clipped };
}

function visibleLine(item) {
  if (item == null) return unavailable();
  const { text, leftClipped: left = false, rightClipped: right = false } =
    typeof item === 'string' ? { text: item } : item;
  if (typeof text !== 'string' || typeof left !== 'boolean' || typeof right !== 'boolean') {
    throw new TypeError('Invalid visible context fragment.');
  }
  const { prefix, clipped } = readPrefix(text, visibleLimit, right);
  if (lineBreak.test(prefix)) return unavailable();
  return prepareLine(left ? prefix.replace(/^[\uDC00-\uDFFF]/u, '') : prefix, left, clipped, false);
}

/**
 * Order matches CATJINT8 v2: three left slots, two right slots, then two visible
 * fragments ordered by distance. A null source means it was not acquired.
 */
export function extractCaretContext({
  context = null, leftClipped = false, followingContext = null, rightClipped = false, visibleContext = [],
} = {}) {
  if (followingContext !== null && typeof followingContext !== 'string' ||
      typeof rightClipped !== 'boolean' || !Array.isArray(visibleContext) || visibleContext.length > 2) {
    throw new TypeError('Invalid right or visible context.');
  }
  const following = [];
  if (followingContext !== null) {
    const { prefix, clipped } = readPrefix(followingContext, followingLimit, rightClipped);
    const lines = prefix.split(lineBreak);
    for (let i = 0; i < Math.min(lines.length, 2); ++i) {
      following.push(prepareLine(lines[i], false, clipped && i === lines.length - 1, false));
    }
  }
  while (following.length < 2) following.push(unavailable());
  const visible = Array.from({ length: 2 }, (_, i) => visibleLine(visibleContext[i]));
  return [...extractContext(context, { leftClipped }), ...following, ...visible];
}

// Validate complete fields individually. Acquired context may be clipped
// inside a surrogate pair and is handled separately by the readers above.
export function isWellFormedText(value) {
  return typeof value === 'string' && value.isWellFormed();
}

/** Folds kana for comparison while preserving the original candidate and reading. */
export function normalizeReading(text) {
  if (!isWellFormedText(text)) {
    throw new TypeError('Reading must be well-formed UTF-16.');
  }

  const wideKana = text.replace(/[\uFF66-\uFF9F]+/gu, run => run.normalize('NFKC'));
  // Decompose voiced kana so exceptional forms such as ヷ also fold.
  return wideKana.normalize('NFD')
    .replace(/[\u30A1-\u30F6\u30FD-\u30FE]/gu,
      kana => String.fromCharCode(kana.charCodeAt(0) - 0x60))
    .normalize('NFC');
}
