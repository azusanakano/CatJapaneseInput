//! Corrections are stored oldest first. The C++ owner keeps the backing
//! strings so existing readers can borrow a span without copying the history.

use crate::{guard, normalize, slice, Bytes, Correction, CorrectionView, Segment, SegmentView};
use std::ffi::c_void;
use std::str;

const FORMAT: &[u8] = b"CATJC1";
pub(crate) const MAX_ENTRIES: usize = 256;
pub(crate) const MAX_FIELD: usize = 96;
const MAX_ANCHOR: usize = 72;
const MAX_INPUT_ANCHOR: usize = 4 * 128;
pub(crate) const MAX_SERIALIZED: usize = 8 + MAX_ENTRIES * (10 + 3 * MAX_FIELD + 2 * MAX_ANCHOR);
const MIN_SHARED_KANA: usize = 3;

fn field(text: &[u8], reading: bool) -> Option<Vec<u8>> {
    if text.is_empty() || text.len() > MAX_FIELD || text.iter().any(u8::is_ascii_control) {
        return None;
    }
    normalize(text, reading).filter(|s| s.len() <= MAX_FIELD)
}

fn anchor(text: &[u8], preceding: bool) -> Option<Vec<u8>> {
    if text.len() > MAX_INPUT_ANCHOR || text.iter().any(u8::is_ascii_control) {
        return None;
    }
    let mut normalized = String::from_utf8(normalize(text, true)?).ok()?;
    if normalized.len() > MAX_ANCHOR {
        // Keep the edge next to the correction without splitting a scalar.
        if preceding {
            let mut start = normalized.len() - MAX_ANCHOR;
            while !normalized.is_char_boundary(start) {
                start += 1;
            }
            normalized.drain(..start);
        } else {
            let mut end = MAX_ANCHOR;
            while !normalized.is_char_boundary(end) {
                end -= 1;
            }
            normalized.truncate(end);
        }
    }
    Some(normalized.into_bytes())
}

pub(crate) fn context(reading: &[u8], preceding: &[u8], following: &[u8]) -> Option<Correction> {
    Some(Correction {
        reading: field(reading, true)?,
        preceding_reading: anchor(preceding, true)?,
        following_reading: anchor(following, false)?,
        ..Correction::default()
    })
}

impl<T: AsRef<[u8]>> Correction<T> {
    fn key(&self) -> [&[u8]; 3] {
        [
            self.reading.as_ref(),
            self.preceding_reading.as_ref(),
            self.following_reading.as_ref(),
        ]
    }
}

pub(crate) fn normalized(entry: Correction<&[u8]>) -> Option<Correction> {
    let mut result = context(
        entry.reading,
        entry.preceding_reading,
        entry.following_reading,
    )?;
    result.rejected = field(entry.rejected, false)?;
    result.accepted = field(entry.accepted, false)?;
    if result.rejected == result.accepted {
        return None;
    }
    if !entry.original_head.is_empty() {
        // A → B → C should apply to A. Reverting to A instead records B → A.
        let original = field(entry.original_head, false)?;
        if original != result.accepted {
            result.rejected = original;
        }
    }
    Some(result)
}

fn find_retyped_correction(
    original: &[Segment<&[u8]>],
    replacement: &[Segment<&[u8]>],
    mut offset_utf16: usize,
) -> Option<Correction> {
    if replacement.is_empty() {
        return None;
    }
    let start = original.len().checked_sub(replacement.len())?;
    for part in &original[..start] {
        let value = str::from_utf8(part.value).ok()?;
        offset_utf16 = offset_utf16.checked_sub(value.encode_utf16().count())?;
    }
    if offset_utf16 != 0 {
        return None;
    }

    let mut change = None;
    for (i, after) in replacement.iter().enumerate() {
        let index = start + i;
        let before = &original[index];
        let reading = field(before.reading, true)?;
        if field(after.reading, true)? != reading {
            return None;
        }
        let rejected = field(before.value, false)?;
        let accepted = field(after.value, false)?;
        if rejected == accepted {
            continue;
        }
        if change.is_some() {
            return None;
        }
        change = Some(Correction {
            reading,
            rejected,
            accepted,
            preceding_reading: original[..index]
                .last()
                .map(|s| s.reading.to_vec())
                .unwrap_or_default(),
            following_reading: original
                .get(index + 1)
                .map(|s| s.reading.to_vec())
                .unwrap_or_default(),
            ..Correction::default()
        });
    }
    change
}

// An anchor only needs its three adjacent hiragana and, on the left, one
// more to override a conflict. Decode the normalized query once per segment.
pub(crate) fn kana_count(text: &[u8], preceding: bool) -> u8 {
    let Ok(text) = str::from_utf8(text) else {
        return 0;
    };
    let kana = |c: &char| ('ぁ'..='ゖ').contains(c);
    if preceding {
        text.chars()
            .rev()
            .take(MIN_SHARED_KANA + 1)
            .take_while(kana)
            .count() as u8
    } else {
        text.chars().take(MIN_SHARED_KANA).take_while(kana).count() as u8
    }
}

// All hiragana in this range are three bytes. An equal edge inherits the
// query's validated character boundaries, but the rest of an arbitrary
// saved Correction can still be malformed. Only validate it on a hit.
#[inline]
fn shared_kana(saved: &[u8], current: &[u8], preceding: bool, count: u8) -> usize {
    const THREE: usize = MIN_SHARED_KANA * 3;
    const FOUR: usize = THREE + 3;
    if usize::from(count) < MIN_SHARED_KANA || saved.len() < THREE || current.len() < THREE {
        return 0;
    }
    let (matched, rest) = if preceding {
        if saved.last_chunk::<THREE>() != current.last_chunk::<THREE>() {
            return 0;
        }
        if usize::from(count) > MIN_SHARED_KANA
            && saved.len() >= FOUR
            && saved.last_chunk::<FOUR>() == current.last_chunk::<FOUR>()
        {
            (MIN_SHARED_KANA + 1, &saved[..saved.len() - FOUR])
        } else {
            (MIN_SHARED_KANA, &saved[..saved.len() - THREE])
        }
    } else {
        if saved.first_chunk::<THREE>() != current.first_chunk::<THREE>() {
            return 0;
        }
        (MIN_SHARED_KANA, &saved[THREE..])
    };
    if rest.is_ascii() || str::from_utf8(rest).is_ok() {
        matched
    } else {
        0
    }
}

fn conflicts(saved: &[u8], current: &[u8], shared: usize) -> bool {
    shared < MIN_SHARED_KANA && !saved.is_empty() && !current.is_empty() && saved != current
}

// Discriminants are shared with CorrectionMatch in catj_correction_history.h.
#[repr(u8)]
#[derive(Clone, Copy, PartialEq, Eq, PartialOrd, Ord)]
pub(crate) enum Match {
    None = 0,
    Similar = 1,
    Exact = 2,
}

pub(crate) fn match_context(
    left: &[u8],
    right: &[u8],
    preceding: &[u8],
    following: &[u8],
    suffix_count: u8,
    prefix_count: u8,
) -> Match {
    if left == preceding && right == following {
        return Match::Exact;
    }
    // An extra shared kana on the left overrides a conflicting right side.
    let suffix = shared_kana(left, preceding, true, suffix_count);
    if suffix > MIN_SHARED_KANA {
        return Match::Similar;
    }
    if conflicts(left, preceding, suffix) {
        return Match::None;
    }
    if suffix == MIN_SHARED_KANA && (right.is_empty() || following.is_empty() || right == following)
    {
        return Match::Similar;
    }
    let prefix = shared_kana(right, following, false, prefix_count);
    if conflicts(right, following, prefix) || suffix.max(prefix) < MIN_SHARED_KANA {
        Match::None
    } else {
        Match::Similar
    }
}

fn read_u16(bytes: &mut &[u8]) -> Option<usize> {
    let value = u16::from_le_bytes(bytes.get(..2)?.try_into().ok()?);
    *bytes = &bytes[2..];
    Some(value as usize)
}

fn read_field<'a>(bytes: &mut &'a [u8], limit: usize) -> Option<&'a [u8]> {
    let len = read_u16(bytes)?;
    if len > limit {
        return None;
    }
    let value = bytes.get(..len)?;
    *bytes = &bytes[len..];
    Some(value)
}

pub(crate) fn deserialize(bytes: &[u8]) -> Option<Vec<Correction>> {
    if bytes.len() > MAX_SERIALIZED {
        return None;
    }
    let mut bytes = bytes.strip_prefix(FORMAT)?;
    let count = read_u16(&mut bytes)?;
    if count > MAX_ENTRIES {
        return None;
    }
    let mut entries = Vec::with_capacity(count);
    for _ in 0..count {
        let entry = normalized(Correction {
            reading: read_field(&mut bytes, MAX_FIELD)?,
            rejected: read_field(&mut bytes, MAX_FIELD)?,
            accepted: read_field(&mut bytes, MAX_FIELD)?,
            preceding_reading: read_field(&mut bytes, MAX_ANCHOR)?,
            following_reading: read_field(&mut bytes, MAX_ANCHOR)?,
            original_head: &[],
        })?;
        if entries
            .iter()
            .any(|saved: &Correction| saved.key() == entry.key())
        {
            return None;
        }
        entries.push(entry);
    }
    bytes.is_empty().then_some(entries)
}

// Keep the profile worker and the synchronous Mozc adapter on one record
// format and replacement policy, regardless of which side owns the strings.
pub(crate) fn evict_index<'a>(
    mut entries: impl ExactSizeIterator<Item = Correction<&'a [u8]>>,
    entry: &Correction,
) -> usize {
    let len = entries.len();
    entries
        .position(|saved| saved.key() == entry.key())
        .unwrap_or(if len == MAX_ENTRIES { 0 } else { len })
}

pub(crate) fn serialize<'a>(
    entries: impl ExactSizeIterator<Item = Correction<&'a [u8]>>,
) -> Vec<u8> {
    let mut bytes = FORMAT.to_vec();
    bytes.extend_from_slice(&(entries.len() as u16).to_le_bytes());
    for entry in entries {
        for value in [
            entry.reading,
            entry.rejected,
            entry.accepted,
            entry.preceding_reading,
            entry.following_reading,
        ] {
            bytes.extend_from_slice(&(value.len() as u16).to_le_bytes());
            bytes.extend_from_slice(value);
        }
    }
    bytes
}

// All input arrays and their fields borrow live C++ storage for the call.
// Output views are copied synchronously, never retained by the receiver.
type Emit = extern "C" fn(*mut c_void, CorrectionView);

#[no_mangle]
unsafe extern "C" fn catj_correction_record(
    entries: *const CorrectionView,
    len: usize,
    entry: CorrectionView,
    output: *mut c_void,
    emit: Emit,
) -> usize {
    guard(len, || unsafe {
        let Some(entry) = normalized(entry.borrowed()) else {
            return len;
        };
        let evict = evict_index(
            slice(entries, len).iter().map(|item| item.borrowed()),
            &entry,
        );
        emit(output, (&entry).into());
        evict
    })
}

#[no_mangle]
unsafe extern "C" fn catj_correction_serialize(
    entries: *const CorrectionView,
    len: usize,
    output: *mut c_void,
    emit: extern "C" fn(*mut c_void, Bytes),
) {
    guard((), || unsafe {
        let bytes = serialize(slice(entries, len).iter().map(|item| item.borrowed()));
        emit(output, bytes.as_slice().into());
    });
}

#[no_mangle]
unsafe extern "C" fn catj_correction_deserialize(
    bytes: Bytes,
    output: *mut c_void,
    emit: Emit,
) -> bool {
    guard(false, || unsafe {
        let Some(entries) = deserialize(bytes.as_slice()) else {
            return false;
        };
        for entry in &entries {
            emit(output, entry.into());
        }
        true
    })
}

#[no_mangle]
unsafe extern "C" fn catj_correction_retyped(
    original: *const SegmentView,
    original_len: usize,
    replacement: *const SegmentView,
    replacement_len: usize,
    offset_utf16: usize,
    output: *mut c_void,
    emit: Emit,
) {
    guard((), || unsafe {
        let collect = |data, len| {
            slice::<SegmentView>(data, len)
                .iter()
                .map(|part| part.borrowed())
                .collect::<Vec<_>>()
        };
        if let Some(change) = find_retyped_correction(
            &collect(original, original_len),
            &collect(replacement, replacement_len),
            offset_utf16,
        ) {
            emit(output, (&change).into());
        }
    });
}

#[no_mangle]
unsafe extern "C" fn catj_correction_prepare_context(
    reading: Bytes,
    preceding: Bytes,
    following: Bytes,
    output: *mut c_void,
    emit: extern "C" fn(*mut c_void, CorrectionView, u8, u8),
) {
    guard((), || unsafe {
        if let Some(key) = context(
            reading.as_slice(),
            preceding.as_slice(),
            following.as_slice(),
        ) {
            emit(
                output,
                (&key).into(),
                kana_count(&key.preceding_reading, true),
                kana_count(&key.following_reading, false),
            );
        }
    });
}

#[no_mangle]
unsafe extern "C" fn catj_correction_match_prepared(
    left: Bytes,
    right: Bytes,
    preceding: Bytes,
    following: Bytes,
    suffix_count: u8,
    prefix_count: u8,
) -> Match {
    guard(Match::None, || unsafe {
        match_context(
            left.as_slice(),
            right.as_slice(),
            preceding.as_slice(),
            following.as_slice(),
            suffix_count,
            prefix_count,
        )
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn catjc1_reads_legacy_fields_and_rejects_partial_records() {
        let bytes = b"CATJC1\x01\0\x01\0a\x01\0A\x01\0B\x02\0xy\x01\0z";
        let entries = deserialize(bytes).unwrap();
        assert_eq!(entries.len(), 1);
        let entry = &entries[0];
        assert_eq!(entry.reading, b"a");
        assert_eq!(entry.rejected, b"A");
        assert_eq!(entry.accepted, b"B");
        assert_eq!(entry.preceding_reading, b"xy");
        assert_eq!(entry.following_reading, b"z");
        assert_eq!(serialize(entries.iter().map(Correction::from)), bytes);
        for end in 0..bytes.len() {
            assert!(deserialize(&bytes[..end]).is_none());
        }
    }

    #[test]
    fn catjc1_rejects_keys_that_collide_after_normalization() {
        let first = Correction {
            reading: "カナ".as_bytes().to_vec(),
            rejected: b"A".to_vec(),
            accepted: b"B".to_vec(),
            preceding_reading: "ｶﾞ".as_bytes().to_vec(),
            following_reading: "ヨ".as_bytes().to_vec(),
            ..Default::default()
        };
        let mut second = Correction {
            reading: "かな".as_bytes().to_vec(),
            rejected: b"B".to_vec(),
            accepted: b"C".to_vec(),
            preceding_reading: "が".as_bytes().to_vec(),
            following_reading: "よ".as_bytes().to_vec(),
            ..Default::default()
        };
        let decode = |other: &Correction| {
            let bytes = serialize([&first, other].into_iter().map(Correction::from));
            deserialize(&bytes)
        };
        assert!(decode(&second).is_none());
        second.following_reading.clear();
        assert_eq!(decode(&second).unwrap().len(), 2);
        second.following_reading = "よ".as_bytes().to_vec();
        second.preceding_reading.clear();
        assert_eq!(decode(&second).unwrap().len(), 2);
    }

    #[test]
    fn only_adjacent_hiragana_contribute_to_a_partial_match() {
        let evidence =
            |a: &[u8], b: &[u8], preceding| shared_kana(a, b, preceding, kana_count(b, preceding));
        assert_eq!(
            evidence("わかうたを".as_bytes(), "うたを".as_bytes(), true),
            3
        );
        assert_eq!(
            evidence("うた、を".as_bytes(), "うた、を".as_bytes(), true),
            0
        );
        // The final characters share the first two UTF-8 bytes.
        assert_eq!(evidence("あいう".as_bytes(), "あいえ".as_bytes(), false), 0);
    }

    #[test]
    fn context_matches_unicode_reference_at_kana_thresholds() {
        // A shared edge stops at a non-hiragana scalar, even if its bytes match.
        let reference = |a: &[u8], b: &[u8], preceding: bool| {
            let (Ok(a), Ok(b)) = (str::from_utf8(a), str::from_utf8(b)) else {
                return 0;
            };
            let same = |&(x, y): &(char, char)| x == y && ('ぁ'..='ゖ').contains(&x);
            if preceding {
                a.chars()
                    .rev()
                    .zip(b.chars().rev())
                    .take_while(same)
                    .count()
            } else {
                a.chars().zip(b.chars()).take_while(same).count()
            }
        };
        let anchors: &[&[u8]] = &[
            b"",
            b"a",
            "を".as_bytes(),
            "あい".as_bytes(),
            "あいう".as_bytes(),
            "あいえ".as_bytes(),
            "🐈あいう".as_bytes(),
            "ぁあいう".as_bytes(),
            "ゖあいう".as_bytes(),
            "\u{3097}あいう".as_bytes(),
            "\u{3040}あいう".as_bytes(),
            "あいう、".as_bytes(),
            "あいう🐈".as_bytes(),
            "あいうえお".as_bytes(),
            "さしすせそあいう".as_bytes(),
            "ぼぽま".as_bytes(),
            b"\xff\xe3\x81\x82\xe3\x81\x84\xe3\x81\x86",
            b"\xe3\x81\x82\xe3\x81\x84\xe3\x81\x86\xff",
        ];
        for &a in anchors {
            for &b in anchors {
                for preceding in [false, true] {
                    assert_eq!(
                        shared_kana(a, b, preceding, kana_count(b, preceding)),
                        match reference(a, b, preceding) {
                            n if n < MIN_SHARED_KANA => 0,
                            n => n.min(MIN_SHARED_KANA + usize::from(preceding)),
                        },
                        "{a:?}, {b:?}, preceding={preceding}"
                    );
                }
            }
        }
        // Check the final decision too. Exactly three common kana on the
        // left still require a non-conflicting right side; four override it.
        for &left in anchors {
            for &before in anchors {
                let suffix = reference(left, before, true);
                for &right in anchors {
                    for &after in anchors {
                        let prefix = reference(right, after, false);
                        let expected = if left == before && right == after {
                            Match::Exact
                        } else if suffix > 3
                            || (suffix.max(prefix) >= 3
                                && (suffix >= 3
                                    || left == before
                                    || left.is_empty()
                                    || before.is_empty())
                                && (prefix >= 3
                                    || right == after
                                    || right.is_empty()
                                    || after.is_empty()))
                        {
                            Match::Similar
                        } else {
                            Match::None
                        };
                        let actual = match_context(
                            left,
                            right,
                            before,
                            after,
                            kana_count(before, true),
                            kana_count(after, false),
                        );
                        assert_eq!(
                            actual as u8, expected as u8,
                            "{left:?}, {right:?}, {before:?}, {after:?}"
                        );
                    }
                }
            }
        }
    }

    #[test]
    fn suffix_alignment_counts_utf16_code_units() {
        let original = [
            Segment {
                reading: b"cat".as_slice(),
                value: "🐈".as_bytes(),
            },
            Segment {
                reading: b"x",
                value: b"A",
            },
        ];
        let replacement = [Segment {
            reading: b"x".as_slice(),
            value: b"B",
        }];
        assert!(find_retyped_correction(&original, &replacement, 1).is_none());
        let change = find_retyped_correction(&original, &replacement, 2).unwrap();
        assert_eq!(change.preceding_reading, b"cat");
    }
}
