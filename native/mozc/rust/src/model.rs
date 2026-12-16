//! CATJINT8 v1/v2. Normalize candidate features before computing scores.
//! No pointer into a caller's model, history, or feature strings is retained.

use crate::{guard, slice, Bytes};
use std::{array, ops::Range, ptr, str};

const BEFORE: usize = 3;
const CARET: usize = 7;
const FIELDS: usize = 7;
const BUCKETS: usize = 32_768;
const EMBEDDING: usize = 32;
const FIRST: usize = 64;
const SECOND: usize = 32;
const WEIGHTS: usize = 88 + 7 * 8;
const CONVERSION: u8 = 1;
const PREDICTION: u8 = 2;

const fn input_width(lines: usize) -> usize {
    (lines + FIELDS) * EMBEDDING + lines * 5 + 6
}

const fn binary_size(lines: usize) -> usize {
    WEIGHTS + BUCKETS * EMBEDDING + input_width(lines) * FIRST + FIRST + FIRST * SECOND + SECOND * 3
}

struct Tensor {
    values: Box<[i8]>,
    scale: f64,
}

struct Model {
    line_count: usize,
    modes: u8,
    embedding: Tensor,
    first: Dense<FIRST>,
    first_bias: Tensor,
    second: Dense<SECOND>,
    second_bias: Tensor,
    conversion: Tensor,
    prediction: Tensor,
}

impl Model {
    fn load(bytes: &[u8], dictionary: &[u8]) -> Option<Self> {
        let header = bytes.get(..WEIGHTS)?;
        let line_count = match u32::from_le_bytes(header[8..12].try_into().ok()?) {
            1 => BEFORE,
            2 => CARET,
            _ => return None,
        };
        let modes = header[80];
        if bytes.len() != binary_size(line_count)
            || &header[..8] != b"CATJINT8"
            || header[12..16] != 0x0011_0000_u32.to_le_bytes()
            || &header[16..80] != dictionary
            || !dictionary
                .iter()
                .all(|&b| matches!(b, b'0'..=b'9' | b'a'..=b'f'))
            || modes & !(CONVERSION | PREDICTION) != 0
            || header[81..88].iter().any(|&b| b != 0)
            || bytes[WEIGHTS..].contains(&0x80)
        {
            return None;
        }
        // Parameter order and little-endian scales match tools/mozc/export-model.mjs.
        let mut scales = header[88..].chunks_exact(8);
        let mut offset = WEIGHTS;
        let mut tensor = |len: usize| {
            let scale = f64::from_le_bytes(scales.next()?.try_into().ok()?);
            // Reject scales that could produce an infinite JS Float32 weight.
            if scale <= 0.0 || !((scale * 127.0) as f32).is_finite() {
                return None;
            }
            let data = bytes.get(offset..offset + len)?;
            offset += len;
            let values = data.iter().map(|&b| b as i8).collect();
            Some(Tensor { values, scale })
        };
        Some(Self {
            line_count,
            modes,
            embedding: tensor(BUCKETS * EMBEDDING)?,
            first: Dense::from_rows(tensor(input_width(line_count) * FIRST)?),
            first_bias: tensor(FIRST)?,
            second: Dense::from_rows(tensor(FIRST * SECOND)?),
            second_bias: tensor(SECOND)?,
            conversion: tensor(SECOND)?,
            prediction: tensor(SECOND)?,
        })
    }
}

type Embedding = [f64; EMBEDDING];

fn line_break(c: char) -> bool {
    matches!(c, '\r' | '\n' | '\u{85}' | '\u{2028}' | '\u{2029}')
}

#[derive(Clone, Default)]
struct Sum {
    values: [i32; EMBEDDING],
    count: usize,
}

impl Sum {
    // Hash Unicode scalars, restarting at line boundaries. Integer pooling
    // retains the exact contribution of repeated 1-, 2- and 3-grams.
    fn add<const BACKGROUND: bool>(&mut self, line: &str, weights: &Tensor) {
        const ZERO: [i8; EMBEDDING] = [0; EMBEDDING];
        let row = |hash: u32| {
            let start = (hash as usize & (BUCKETS - 1)) * EMBEDDING;
            &weights.values[start..start + EMBEDDING]
        };
        let mut previous_one = 0;
        let mut previous_two = 0;
        // Pack more independent channels into a vector. Even three rows
        // per scalar fit in i16 for this many points. Only the partial
        // sums restart at a block boundary, not the rolling n-grams.
        const BLOCK: usize = i16::MAX as usize / (3 * 128);
        let mut chars = line.chars();
        let mut i = 0;
        while !chars.as_str().is_empty() {
            let mut partial = [0i16; EMBEDDING];
            for point in chars.by_ref().take(BLOCK) {
                if BACKGROUND && line_break(point) {
                    i = 0;
                    continue;
                }
                let hash = |seed: u32| (seed ^ point as u32).wrapping_mul(16_777_619);
                let one = hash(2_166_136_261);
                let two = hash(previous_one);
                let a = row(one);
                let b = if i > 0 { row(two) } else { &ZERO };
                let c = if i > 1 {
                    row(hash(previous_two))
                } else {
                    &ZERO
                };
                for j in 0..EMBEDDING {
                    partial[j] += i16::from(a[j]) + i16::from(b[j]) + i16::from(c[j]);
                }
                i += 1;
                self.count += i.min(3);
                previous_one = one;
                previous_two = two;
            }
            for (sum, value) in self.values.iter_mut().zip(partial) {
                *sum += i32::from(value);
            }
        }
    }

    fn finish(&self, scale: f64) -> Embedding {
        if self.count == 0 {
            return [0.0; EMBEDDING];
        }
        self.values
            .map(|value| f64::from(value) / self.count as f64 * scale)
    }
}

fn dot(input: &[f64], weights: &[i8]) -> f64 {
    input
        .iter()
        .zip(weights)
        .fold(0.0, |sum, (&x, &w)| sum + x * f64::from(w))
}

// One contiguous column per input. Transpose once at load time so the
// compiler can vectorize across independent outputs without reordering the
// floating-point additions for any one output. An f32 represents every
// signed byte exactly. Widen only these two small tensors on load; the
// embedding table stays INT8 and the multiply/add steps stay f64.
struct Dense<const N: usize> {
    columns: Box<[[f32; N]]>,
    scale: f64,
}

impl<const N: usize> Dense<N> {
    fn from_rows(tensor: Tensor) -> Self {
        let width = tensor.values.len() / N;
        let mut columns = vec![[0.0; N]; width].into_boxed_slice();
        for (i, row) in tensor.values.chunks_exact(width).enumerate() {
            for (column, &value) in columns.iter_mut().zip(row) {
                column[i] = f32::from(value);
            }
        }
        Self {
            columns,
            scale: tensor.scale,
        }
    }

    fn apply(&self, input: &[f64], bias: &Tensor) -> [f64; N] {
        debug_assert_eq!(input.len(), self.columns.len());
        let mut sums = [0.0; N];
        for (&x, weights) in input.iter().zip(&self.columns) {
            // Missing context slots, absent neighbors and inactive ReLUs
            // contribute zero to every output.
            if x == 0.0 {
                continue;
            }
            for i in 0..N {
                sums[i] += x * f64::from(weights[i]);
            }
        }
        for (s, &b) in sums.iter_mut().zip(&bias.values) {
            *s = (*s * self.scale + f64::from(b) * bias.scale).max(0.0);
        }
        sums
    }
}

#[derive(Clone, Copy, Default)]
struct Line<'a> {
    text: &'a str,
    has_text: bool,
    is_empty: bool,
    read_truncated: bool,
    retention_truncated: bool,
    cached: Option<&'a Embedding>,
}

// Byte ranges refer only to this owned string. The three slots are aligned
// to the end of the history, including a trailing empty (unfinished) line.
struct History {
    text: Box<str>,
    ranges: [Option<Range<usize>>; BEFORE],
    earlier_end: usize,
    has_background: bool,
    embeddings: [Embedding; BEFORE],
}

impl History {
    fn lines(&self) -> [Line<'_>; BEFORE] {
        array::from_fn(|i| {
            let range = &self.ranges[i];
            let text = range.as_ref().map_or("", |r| &self.text[r.clone()]);
            let has_text = !text.is_empty() || (self.has_background && i + 1 < BEFORE);
            Line {
                text,
                has_text,
                is_empty: range.is_some() && !has_text,
                cached: Some(&self.embeddings[i]),
                ..Line::default()
            }
        })
    }
}

impl Model {
    fn prepare(&self, text: &str) -> Option<History> {
        // Three signed INT8 rows at most per byte. This is well above the
        // product's 32 KiB history but bounds even a direct API call.
        if text.is_empty() || text.len() > i32::MAX as usize / (3 * 127) {
            return None;
        }
        let mut ranges: [Option<Range<usize>>; BEFORE] = [None, None, None];
        // Find only the three visible ranges. Everything before them
        // shares one embedding, so pool it in one pass across line breaks.
        let mut earlier_end = text.len();
        let mut chars = text.char_indices().rev().peekable();
        for slot in ranges.iter_mut().rev() {
            let Some((i, c)) = chars.find(|&(_, c)| line_break(c)) else {
                *slot = Some(0..earlier_end);
                earlier_end = 0;
                break;
            };
            *slot = Some(i + c.len_utf8()..earlier_end);
            earlier_end = i;
            if c == '\n' && chars.next_if(|&(_, c)| c == '\r').is_some() {
                earlier_end -= 1;
            }
        }
        let mut earlier = Sum::default();
        earlier.add::<true>(&text[..earlier_end], &self.embedding);

        // Both completed slots share older background. The current line
        // never inherits its n-grams or its surface matches.
        let mut has_text = false;
        let embeddings = array::from_fn(|i| {
            let mut sum = if i + 1 < BEFORE {
                earlier.clone()
            } else {
                Sum::default()
            };
            if let Some(range) = &ranges[i] {
                sum.add::<false>(&text[range.clone()], &self.embedding);
            }
            has_text |= sum.count != 0;
            sum.finish(self.embedding.scale)
        });
        has_text.then(|| History {
            text: text.into(),
            ranges,
            earlier_end,
            has_background: earlier.count != 0,
            embeddings,
        })
    }

    fn embed(&self, text: &str) -> Option<Embedding> {
        if text.len() > 128 * 4 || text.chars().count() > 128 {
            return None;
        }
        let mut sum = Sum::default();
        sum.add::<false>(text, &self.embedding);
        Some(sum.finish(self.embedding.scale))
    }

    fn score(
        &self,
        mode: u8,
        candidate: &Candidate,
        lines: &[Line],
        earlier: &str,
    ) -> Option<(f64, bool)> {
        if self.modes & mode == 0 {
            return Some((0.0, false));
        }
        let head = match mode {
            CONVERSION => &self.conversion,
            PREDICTION => &self.prediction,
            _ => return None,
        };
        let mut input = [0.0; input_width(CARET)];
        let flags = (self.line_count + FIELDS) * EMBEDDING;
        for (i, &field) in candidate.fields.iter().enumerate() {
            if field.is_empty() {
                if i < 3 {
                    return None;
                }
                continue;
            }
            let offset = (self.line_count + i) * EMBEDDING;
            // The segment and candidate commonly have identical readings.
            if i == 1 && field == candidate.fields[0] {
                input.copy_within(offset - EMBEDDING..offset, offset);
                continue;
            }
            input[offset..offset + EMBEDDING].copy_from_slice(&self.embed(field)?);
        }
        let earlier_match = earlier.contains(candidate.surface);
        let mut any_match = earlier_match;
        let flag = |value: bool| f64::from(u8::from(value));
        for (i, line) in lines.iter().take(self.line_count).enumerate() {
            let out = &mut input[i * EMBEDDING..(i + 1) * EMBEDDING];
            match line.cached {
                Some(cached) => out.copy_from_slice(cached),
                None => out.copy_from_slice(&self.embed(line.text)?),
            }
            let matched = line.has_text
                && ((earlier_match && i + 1 < lines.len())
                    || line.text.contains(candidate.surface));
            any_match |= matched;
            let start = flags + i * 5;
            input[start..start + 5].copy_from_slice(&[
                flag(line.has_text),
                flag(line.is_empty),
                flag(line.read_truncated),
                flag(line.retention_truncated),
                flag(matched),
            ]);
        }
        let index = candidate.index.unwrap_or(0) as f64;
        let cost_feature = match candidate.costs {
            None => 0.0,
            Some((cost, baseline)) if cost.is_finite() && baseline.is_finite() => {
                ((cost - baseline) / 1024.0).tanh()
            }
            _ => return None,
        };
        let input = &mut input[..input_width(self.line_count)];
        input[flags + self.line_count * 5..].copy_from_slice(&[
            flag(candidate.previous_fixed),
            flag(candidate.next_fixed),
            flag(candidate.index.is_some()),
            index / (8.0 + index),
            flag(candidate.costs.is_some()),
            cost_feature,
        ]);
        let first = self.first.apply(input, &self.first_bias);
        let second = self.second.apply(&first, &self.second_bias);
        Some((head.scale * dot(&second, &head.values), any_match))
    }
}

struct Candidate<'a> {
    fields: [&'a str; FIELDS],
    surface: &'a str,
    index: Option<usize>,
    costs: Option<(f64, f64)>,
    previous_fixed: bool,
    next_fixed: bool,
}

// Mirrors catj_context_model.cc. Borrowed data is only accessed during the
// call. A successful load/prepare transfers a Box to its C++ shared_ptr,
// whose deleter invokes the corresponding free function exactly once.
#[repr(C)]
struct ModelFeatures {
    fields: [Bytes; FIELDS],
    surface: Bytes,
    index: usize,
    cost: f64,
    baseline: f64,
    previous_fixed: u8,
    next_fixed: u8,
    has_index: u8,
    has_cost: u8,
    has_surface: u8,
}

#[repr(C)]
struct ModelLine {
    text: Bytes,
    has_text: u8,
    is_empty: u8,
    read_truncated: u8,
    retention_truncated: u8,
}

unsafe fn decode(bytes: &Bytes) -> Option<&str> {
    str::from_utf8(unsafe { bytes.as_slice() }).ok()
}

#[no_mangle]
unsafe extern "C" fn catj_model_load(
    binary: Bytes,
    dictionary: Bytes,
    line_count: *mut usize,
    modes: *mut u8,
) -> *mut Model {
    guard(ptr::null_mut(), || {
        extern "C" {
            fn utf8proc_unicode_version() -> *const std::ffi::c_char;
        }
        if std::ffi::CStr::from_ptr(utf8proc_unicode_version()).to_bytes() != b"17.0.0" {
            return ptr::null_mut();
        }
        let Some(model) = Model::load(binary.as_slice(), dictionary.as_slice()) else {
            return ptr::null_mut();
        };
        *line_count = model.line_count;
        *modes = model.modes;
        Box::into_raw(Box::new(model))
    })
}

#[no_mangle]
unsafe extern "C" fn catj_model_free(model: *mut Model) {
    if !model.is_null() {
        drop(Box::from_raw(model));
    }
}

#[no_mangle]
unsafe extern "C" fn catj_model_prepare(model: *const Model, text: Bytes) -> *mut History {
    guard(ptr::null_mut(), || {
        let prepared = model.as_ref().and_then(|m| m.prepare(decode(&text)?));
        prepared.map_or(ptr::null_mut(), |h| Box::into_raw(Box::new(h)))
    })
}

#[no_mangle]
unsafe extern "C" fn catj_model_history_contains(history: &History, surface: Bytes) -> bool {
    // Preparation already validated and copied the full history into a Box<str>.
    guard(false, || unsafe {
        decode(&surface).is_some_and(|term| history.text.contains(term))
    })
}

#[no_mangle]
unsafe extern "C" fn catj_model_history_free(history: *mut History) {
    if !history.is_null() {
        drop(Box::from_raw(history));
    }
}

#[no_mangle]
unsafe extern "C" fn catj_model_score_with_match(
    model: *const Model,
    mode: u8,
    candidate: *const ModelFeatures,
    lines: *const ModelLine,
    count: usize,
    history: *const History,
    matched: *mut bool,
) -> f64 {
    guard(None, || {
        let model = model.as_ref()?;
        let raw = candidate.as_ref()?;
        // Reuse identical readings. Malformed optional neighbors have no
        // features, while invalid required fields cancel the comparison.
        let same = raw.fields[0].as_slice() == raw.fields[1].as_slice();
        let mut values: [Vec<u8>; FIELDS] = array::from_fn(|_| Vec::new());
        for (i, value) in values.iter_mut().enumerate() {
            if i == 1 && same {
                continue;
            }
            match crate::unicode::bounded_feature(raw.fields[i].as_slice()) {
                Some(bytes) => *value = bytes,
                None if i < 3 => return None,
                None => {}
            }
        }
        let mut fields = [""; FIELDS];
        for (field, value) in fields.iter_mut().zip(&values) {
            *field = str::from_utf8(value).ok()?;
        }
        if same {
            fields[1] = fields[0];
        }
        let nfc;
        let surface = if raw.has_surface != 0 {
            decode(&raw.surface)?
        } else {
            nfc = crate::normalize(raw.fields[2].as_slice(), false)?;
            str::from_utf8(&nfc).ok()?
        };
        let candidate = Candidate {
            fields,
            surface,
            index: (raw.has_index != 0).then_some(raw.index),
            costs: (raw.has_cost != 0).then_some((raw.cost, raw.baseline)),
            previous_fixed: raw.previous_fixed != 0,
            next_fixed: raw.next_fixed != 0,
        };
        if let Some(history) = history.as_ref() {
            let earlier = &history.text[..history.earlier_end];
            let (score, found) = model.score(mode, &candidate, &history.lines(), earlier)?;
            if let Some(matched) = matched.as_mut() {
                // Earlier text and the three slots cover everything except
                // their separators. Only a multiline surface can span one.
                *matched =
                    found || (surface.contains(line_break) && history.text.contains(surface));
            }
            return Some(score);
        }
        if count > model.line_count {
            return None;
        }
        let mut live = [Line::default(); CARET];
        for (line, view) in live.iter_mut().zip(slice(lines, count)) {
            // Reject overlong byte strings before spending time validating UTF-8.
            if view.text.len > 128 * 4 {
                return None;
            }
            *line = Line {
                text: decode(&view.text)?,
                has_text: view.has_text != 0,
                is_empty: view.is_empty != 0,
                read_truncated: view.read_truncated != 0,
                retention_truncated: view.retention_truncated != 0,
                cached: None,
            };
        }
        model
            .score(mode, &candidate, &live[..count], "")
            .map(|s| s.0)
    })
    .unwrap_or(f64::NAN)
}

#[cfg(test)]
mod tests {
    use super::*;

    const HASH: [u8; 64] = [b'a'; 64];

    fn fixture(lines: usize) -> Vec<u8> {
        let mut bytes = vec![0; binary_size(lines)];
        bytes[..8].copy_from_slice(b"CATJINT8");
        bytes[8] = if lines == BEFORE { 1 } else { 2 };
        bytes[12..16].copy_from_slice(&0x0011_0000_u32.to_le_bytes());
        bytes[16..80].copy_from_slice(&HASH);
        bytes[80] = CONVERSION | PREDICTION;
        for scale in bytes[88..WEIGHTS].chunks_exact_mut(8) {
            scale.copy_from_slice(&1.0_f64.to_le_bytes());
        }
        bytes
    }

    #[test]
    fn prepared_recurrence_keeps_nuls_and_rejects_invalid_surfaces() {
        let model = Model::load(&fixture(CARET), &HASH).unwrap();
        let history = model.prepare("白い紙\0が").unwrap();
        let found = |term: &[u8]| unsafe { catj_model_history_contains(&history, term.into()) };
        assert!(found("紙\0が".as_bytes()));
        assert!(!found("紙\0か".as_bytes()));
        assert!(!found("紙が".as_bytes()));
        assert!(!found(&[0x81]));
    }

    #[test]
    fn history_ranges_match_forward_scan_with_empty_and_mixed_lines() {
        let model = Model::load(&fixture(CARET), &HASH).unwrap();
        let check = |text: &str| {
            let mut lines = Vec::new();
            let mut start = 0;
            let mut chars = text.char_indices().peekable();
            while let Some((end, c)) = chars.next() {
                if matches!(c, '\r' | '\n' | '\u{85}' | '\u{2028}' | '\u{2029}') {
                    lines.push(start..end);
                    start = end + c.len_utf8();
                    if c == '\r' && chars.next_if(|&(_, c)| c == '\n').is_some() {
                        start += 1;
                    }
                }
            }
            lines.push(start..text.len());
            let actual = model.prepare(text).unwrap();
            for (i, range) in actual.ranges.iter().rev().enumerate() {
                assert_eq!(range.as_ref(), lines.iter().rev().nth(i), "{text:?}");
            }
            let earlier_end = lines.iter().rev().nth(BEFORE).map_or(0, |r| r.end);
            assert_eq!(actual.earlier_end, earlier_end, "{text:?}");
        };
        check("字");
        check("字\r\n");
        check("\r\n字\r\n");
        let breaks = ["\r", "\n", "\r\n", "\u{85}", "\u{2028}", "\u{2029}"];
        for a in breaks {
            for b in breaks {
                for c in breaks {
                    check(&format!("古{a}魚{b}😀{c}今"));
                    check(&format!("古{a}{b}魚{c}"));
                    check(&format!("古{b}魚{a}{b}{c}"));
                }
            }
        }
    }

    #[test]
    fn blocked_pooling_matches_independent_ngrams() {
        let weights = Tensor {
            values: (0..BUCKETS * EMBEDDING)
                .map(|i| match i % EMBEDDING {
                    0 => 127,
                    1 => -127,
                    _ => ((i * 137 + i / 7) % 255) as i8,
                })
                .collect(),
            scale: 1.0,
        };
        for n in [1, 84, 85, 86, 170, 1024] {
            let text = format!(
                "{}\r\n肉\u{85}魚\u{2028}野菜\u{2029}a\rb\n\n",
                "字".repeat(n)
            );
            let mut actual = Sum::default();
            actual.add::<true>(&text, &weights);
            let mut expected = Sum::default();
            for line in text.split(line_break) {
                let chars: Vec<_> = line.chars().collect();
                for len in 1..=3 {
                    for gram in chars.windows(len) {
                        let hash = gram.iter().fold(2_166_136_261_u32, |h, &c| {
                            (h ^ c as u32).wrapping_mul(16_777_619)
                        });
                        let start = hash as usize % BUCKETS * EMBEDDING;
                        for (j, sum) in expected.values.iter_mut().enumerate() {
                            *sum += i32::from(weights.values[start + j]);
                        }
                        expected.count += 1;
                    }
                }
            }
            assert_eq!(actual.count, expected.count);
            assert_eq!(actual.values, expected.values);
        }
    }

    #[test]
    fn dense_matches_row_order_bit_for_bit() {
        fn check<const N: usize>(width: usize) {
            let tensor = |len: usize| Tensor {
                values: (0..len).map(|i| ((i * 179 + i / 7) % 255) as i8).collect(),
                scale: 0.0031,
            };
            let bias = tensor(N);
            let rows = tensor(width * N);
            let layer = Dense::<N>::from_rows(tensor(width * N));
            for stride in [1, 3, width + 1] {
                let xs: Vec<_> = (0..width)
                    .map(|i| {
                        if i % stride == 0 {
                            0.0
                        } else {
                            (i as f64 - 31.0) / 129.0
                        }
                    })
                    .collect();
                let actual = layer.apply(&xs, &bias);
                for (i, row) in rows.values.chunks_exact(width).enumerate() {
                    let sum = dot(&xs, row) * rows.scale + f64::from(bias.values[i]) * bias.scale;
                    assert_eq!(actual[i].to_bits(), sum.max(0.0).to_bits());
                }
            }
        }
        check::<FIRST>(input_width(BEFORE));
        check::<FIRST>(input_width(CARET));
        check::<SECOND>(FIRST);
    }

    #[test]
    fn rejects_noncanonical_headers_and_scales() {
        assert_eq!(binary_size(BEFORE), 1_072_752);
        assert_eq!(binary_size(CARET), 1_082_224);
        let mut bytes = fixture(BEFORE);
        for offset in [8, 12, 81, 87] {
            bytes[offset] ^= 1;
            assert!(Model::load(&bytes, &HASH).is_none());
            bytes[offset] ^= 1;
        }
        bytes[16] = b'A';
        assert!(Model::load(&bytes, &bytes[16..80]).is_none());
        bytes[16] = b'a';
        for scale in [0.0, -1.0, f64::NAN, f64::INFINITY, f64::from(f32::MAX)] {
            bytes[88..96].copy_from_slice(&scale.to_le_bytes());
            assert!(Model::load(&bytes, &HASH).is_none());
        }
    }

    #[test]
    fn owns_prepared_text_and_keeps_background_out_of_the_current_slot() {
        for lines in [BEFORE, CARET] {
            let mut bytes = fixture(lines);
            // Route just the three surface-match flags through both layers.
            let first = WEIGHTS + BUCKETS * EMBEDDING;
            let flags = first + (lines + FIELDS) * EMBEDDING;
            for i in 0..BEFORE {
                bytes[flags + i * 5 + 4] = 1 << i;
            }
            let second = first + input_width(lines) * FIRST + FIRST;
            bytes[second] = 1;
            let head = second + FIRST * SECOND + SECOND;
            bytes[head] = 1;
            bytes[head + SECOND] = 0xff;
            let model = Model::load(&bytes, &HASH).unwrap();
            drop(bytes);
            let history = model
                .prepare(&String::from("肉\r\n魚\u{85}野菜\u{2028}果物"))
                .unwrap();
            let earlier = &history.text[..history.earlier_end];
            assert_eq!(earlier, "肉");
            let mut candidate = Candidate {
                fields: ["肉"; FIELDS],
                surface: "肉",
                index: None,
                costs: None,
                previous_fixed: false,
                next_fixed: false,
            };
            assert_eq!(
                model.score(CONVERSION, &candidate, &history.lines(), earlier),
                Some((3.0, true))
            );
            assert_eq!(
                model.score(PREDICTION, &candidate, &history.lines(), earlier),
                Some((-3.0, true))
            );
            candidate.surface = "果物";
            assert_eq!(
                model.score(CONVERSION, &candidate, &history.lines(), earlier),
                Some((4.0, true))
            );
            candidate.surface = "米";
            assert_eq!(
                model.score(CONVERSION, &candidate, &history.lines(), earlier),
                Some((0.0, false))
            );
            candidate.costs = Some((f64::NAN, 0.0));
            assert!(model
                .score(CONVERSION, &candidate, &history.lines(), earlier)
                .is_none());
        }
    }
}
