//! Decide which Mozc candidates to compare and promote. All accessors
//! return borrowed views into an unchanged Segments collection. Only the
//! caller applies the resulting permutation, after the last deadline check.

use crate::correction::{context, kana_count, match_context, Match, MAX_FIELD};
use crate::unicode::bounded_feature;
use crate::{guard, normalize, Bytes, CorrectionView};
use std::ffi::c_void;

const SLOTS: usize = 8;
const MAX_SEGMENTS: usize = 4;
const MIN_LEAD: f64 = 0.15;
const MIN_GAIN: f64 = 0.15;

#[repr(C)]
struct Segment {
    key: Bytes,
    count: i32,
    fixed: bool,
}

#[derive(Clone, Copy)]
#[repr(C)]
struct Candidate {
    key: Bytes,
    value: Bytes,
    single: bool,
    dictionary: bool,
    immutable: bool,
    command: bool,
    spelling: bool,
    typing: bool,
    partial: bool,
}

impl Candidate {
    fn protected(&self) -> bool {
        self.dictionary || self.immutable || self.command || self.spelling || self.typing
    }

    fn correction_eligible(&self, key: &[u8]) -> bool {
        !self.protected()
            && !self.partial
            && self.single
            && !key.is_empty()
            && key.len() <= MAX_FIELD
            && (1..=MAX_FIELD).contains(&self.value.len)
            && unsafe { self.key.as_slice() } == key
    }
}

#[repr(C)]
struct Source {
    data: *const c_void,
    count: usize,
    segment: extern "C" fn(*const c_void, usize) -> Segment,
    candidate: extern "C" fn(*const c_void, usize, i32) -> Candidate,
}

impl Source {
    fn segment(&self, index: usize) -> Segment {
        assert!(index < self.count);
        (self.segment)(self.data, index)
    }

    fn candidate(&self, index: usize, slot: i32) -> Candidate {
        // All slots come from a range checked against segment.count.
        (self.candidate)(self.data, index, slot)
    }

    fn neighbors(&self, index: usize) -> (Bytes, Bytes) {
        let empty = Bytes::from(&[][..]);
        let left = if index > 0 {
            self.segment(index - 1).key
        } else {
            empty
        };
        let right = if index + 1 < self.count {
            self.segment(index + 1).key
        } else {
            empty
        };
        (left, right)
    }

    fn initial_choice(&self, index: usize, original: i32) -> Option<CorrectionView> {
        let segment = self.segment(index);
        if segment.fixed || segment.count < 1 {
            return None;
        }
        let head = self.candidate(index, 0);
        if !head.correction_eligible(unsafe { segment.key.as_slice() }) {
            return None;
        }
        let (preceding_reading, following_reading) = self.neighbors(index);
        let empty = Bytes::from(&[][..]);
        let original_head = if original > 0 && original < segment.count {
            self.candidate(index, original).value
        } else {
            empty
        };
        Some(CorrectionView {
            reading: segment.key,
            rejected: head.value,
            accepted: empty,
            preceding_reading,
            following_reading,
            original_head,
        })
    }

    fn composition(&self, focus: usize, before: bool) -> Vec<u8> {
        const MAX_CONTEXT: usize = 8;
        const MAX_BYTES: usize = 4 * 128;
        let available = if before {
            focus
        } else {
            self.count - focus - 1
        };
        let mut text = Vec::new();
        for distance in 1..=available.min(MAX_CONTEXT) {
            let index = if before {
                focus - distance
            } else {
                focus + distance
            };
            let segment = self.segment(index);
            let mut part = segment.key;
            if segment.count > 0 {
                let head = self.candidate(index, 0);
                if head.value.len != 0 && head.single && !head.command && !head.partial {
                    part = head.value;
                }
            }
            if part.len == 0 || part.len > MAX_BYTES - text.len() {
                break;
            }
            let piece = unsafe { part.as_slice() };
            let extended = if before {
                [piece, &text].concat()
            } else {
                [&text[..], piece].concat()
            };
            if bounded_feature(&extended).is_none() {
                break;
            }
            text = extended;
        }
        normalize(&text, false).unwrap_or_default()
    }
}

#[repr(C)]
struct Budget {
    deadline: *const c_void,
    expired: extern "C" fn(*const c_void) -> bool,
}

impl Budget {
    fn expired(&self) -> bool {
        (self.expired)(self.deadline)
    }
}

// A zero length means no mutation. The segment still identifies the last
// completed comparison, which is used by the context preview.
#[derive(Clone, Copy)]
#[repr(C)]
struct Promotion {
    segment: usize,
    slots: [i32; SLOTS],
    len: u8,
    exact: bool,
}

const NONE: Promotion = Promotion {
    segment: usize::MAX,
    slots: [0; SLOTS],
    len: 0,
    exact: false,
};

type Score = extern "C" fn(*const c_void, usize, i32, i32) -> f64;
type Entry = extern "C" fn(*const c_void, usize) -> CorrectionView;

fn corrections(
    source: &Source,
    budget: &Budget,
    max_segments: usize,
    history: *const c_void,
    len: usize,
    entry: Entry,
) -> Promotion {
    for index in 0..source.count.min(max_segments) {
        if budget.expired() {
            return NONE;
        }
        let segment = source.segment(index);
        if segment.fixed || segment.count < 2 {
            continue;
        }
        let head = source.candidate(index, 0);
        let key = unsafe { segment.key.as_slice() };
        if !head.correction_eligible(key) {
            continue;
        }
        let (left, right) = source.neighbors(index);
        let Some(query) = (unsafe { context(key, left.as_slice(), right.as_slice()) }) else {
            continue;
        };
        let Some(head) = normalize(unsafe { head.value.as_slice() }, false) else {
            continue;
        };
        let suffix = kana_count(&query.preceding_reading, true);
        let prefix = kana_count(&query.following_reading, false);
        let mut best = Match::None;
        let mut promote = 0;
        for saved in (0..len).rev() {
            if budget.expired() {
                return NONE;
            }
            let item = entry(history, saved);
            let (accepted, rejected) =
                unsafe { (item.accepted.as_slice(), item.rejected.as_slice()) };
            let affirmed = accepted == head;
            if (!affirmed && rejected != head)
                || unsafe { item.reading.as_slice() } != query.reading
            {
                continue;
            }
            let specificity = unsafe {
                match_context(
                    item.preceding_reading.as_slice(),
                    item.following_reading.as_slice(),
                    &query.preceding_reading,
                    &query.following_reading,
                    suffix,
                    prefix,
                )
            };
            // At equal specificity the newest match wins, even if it affirms
            // the current head. Only a present, eligible alternative counts.
            if specificity <= best {
                continue;
            }
            let other = if affirmed { rejected } else { accepted };
            for slot in 1..segment.count {
                if budget.expired() {
                    return NONE;
                }
                let candidate = source.candidate(index, slot);
                if !candidate.correction_eligible(key) {
                    continue;
                }
                let value = unsafe { candidate.value.as_slice() };
                if value != other && normalize(value, false).as_deref() != Some(other) {
                    continue;
                }
                best = specificity;
                promote = if affirmed { 0 } else { slot };
                break;
            }
            if best == Match::Exact {
                break;
            }
        }
        if promote != 0 {
            if budget.expired() {
                return NONE;
            }
            let mut change = Promotion {
                segment: index,
                len: 2,
                exact: best == Match::Exact,
                ..NONE
            };
            change.slots[1] = promote;
            return change;
        }
    }
    NONE
}

fn winning_slot(scores: &[f64]) -> Option<usize> {
    let mut best = 0;
    let mut second = f64::NEG_INFINITY;
    for slot in 1..scores.len() {
        if scores[slot] > scores[best] {
            second = scores[best];
            best = slot;
        } else {
            second = second.max(scores[slot]);
        }
    }
    (best > 0 && scores[best] - second > MIN_LEAD && scores[best] - scores[0] > MIN_GAIN)
        .then_some(best)
}

fn rank(
    source: &Source,
    budget: &Budget,
    prediction: bool,
    scorer: *const c_void,
    score: Score,
) -> Promotion {
    if prediction && source.count != 1 {
        return NONE;
    }
    let mut compared = NONE;
    let mut considered = 0;
    for index in 0..source.count {
        if budget.expired() || considered == MAX_SEGMENTS {
            return compared;
        }
        let segment = source.segment(index);
        if segment.fixed {
            continue;
        }
        let mut normal = [0; SLOTS];
        let mut slots = 0;
        for slot in 0..segment.count {
            if budget.expired() {
                return compared;
            }
            if !source.candidate(index, slot).protected() {
                normal[slots] = slot;
                slots += 1;
                if slots == SLOTS {
                    break;
                }
            }
        }
        if slots < 2 {
            continue;
        }
        considered += 1;
        let segment_key = unsafe { segment.key.as_slice() };
        let Some(reading) = bounded_feature(segment_key) else {
            continue;
        };
        // The segment key is already valid and its normalized reading is
        // necessarily a prefix of itself.
        let eligible_key = |key: &[u8]| {
            key == segment_key
                || bounded_feature(key).is_some_and(|k| !prediction || k.starts_with(&reading))
        };
        let mut result = Promotion {
            segment: index,
            ..NONE
        };
        let mut scores = [0.0; SLOTS];
        let mut count = 0;
        for &slot in &normal[..slots] {
            if budget.expired() {
                return compared;
            }
            let candidate = source.candidate(index, slot);
            if !candidate.single
                || candidate.partial
                || !eligible_key(unsafe { candidate.key.as_slice() })
                || bounded_feature(unsafe { candidate.value.as_slice() }).is_none()
            {
                if slot == normal[0] {
                    break;
                }
                continue;
            }
            let value = score(scorer, index, slot, normal[0]);
            if !value.is_finite() {
                count = 0;
                break;
            }
            result.slots[count] = slot;
            scores[count] = value;
            count += 1;
        }
        if budget.expired() {
            return compared;
        }
        if count < 2 {
            continue;
        }
        compared.segment = index;
        if let Some(best) = winning_slot(&scores[..count]) {
            if budget.expired() {
                return compared;
            }
            result.len = (best + 1) as u8;
            return result;
        }
    }
    compared
}

// Each accessor and its backing collection remain valid for the call. No
// borrowed strings survive the callback which materializes an owned result.
#[no_mangle]
unsafe extern "C" fn catj_correction_candidate(key: Bytes, candidate: Candidate) -> bool {
    guard(false, || {
        candidate.correction_eligible(unsafe { key.as_slice() })
    })
}

#[no_mangle]
extern "C" fn catj_initial_choice(
    source: &Source,
    index: usize,
    applied_index: usize,
    original: i32,
    output: *mut c_void,
    emit: extern "C" fn(*mut c_void, CorrectionView),
) {
    guard((), || {
        let slot = if applied_index == index { original } else { 0 };
        if let Some(choice) = source.initial_choice(index, slot) {
            emit(output, choice);
        }
    })
}

#[no_mangle]
extern "C" fn catj_rank_corrections(
    source: &Source,
    budget: Budget,
    max_segments: usize,
    history: *const c_void,
    len: usize,
    entry: Entry,
) -> Promotion {
    guard(NONE, || {
        corrections(source, &budget, max_segments, history, len, entry)
    })
}

#[no_mangle]
extern "C" fn catj_composition(
    source: &Source,
    focus: usize,
    output: *mut c_void,
    emit: extern "C" fn(*mut c_void, Bytes, Bytes),
) {
    guard((), || {
        if focus >= source.count {
            return;
        }
        let before = source.composition(focus, true);
        let after = source.composition(focus, false);
        emit(output, before.as_slice().into(), after.as_slice().into());
    })
}

#[no_mangle]
extern "C" fn catj_rank_candidates(
    source: &Source,
    budget: Budget,
    prediction: bool,
    scorer: *const c_void,
    score: Score,
) -> Promotion {
    guard(NONE, || rank(source, &budget, prediction, scorer, score))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn promotion_requires_both_strict_margins() {
        assert_eq!(winning_slot(&[0.0, 0.15]), None);
        assert_eq!(winning_slot(&[0.0, 0.150001]), Some(1));
        assert_eq!(winning_slot(&[0.0, 0.31, 0.25]), None);
        assert_eq!(winning_slot(&[0.0, 1.0, 1.0]), None);
        assert_eq!(winning_slot(&[0.0, 1.0, 2.0]), Some(2));
        assert_eq!(winning_slot(&[-2.0, -1.0, -2.0]), Some(1));
    }
}
