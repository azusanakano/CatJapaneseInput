//! Normalization shared by the model, context extractor and corrections.
//! The vendored utf8proc is also linked in tests. All buffers stay Rust-owned.
use crate::{guard, Bytes};
use std::{ffi::c_void, str};

const STABLE: i32 = 1 << 1;
const COMPAT: i32 = 1 << 2;
const COMPOSE: i32 = 1 << 3;
const DECOMPOSE: i32 = 1 << 4;

extern "C" {
    fn utf8proc_decompose(
        input: *const u8,
        len: isize,
        buf: *mut i32,
        size: isize,
        options: i32,
    ) -> isize;
    fn utf8proc_reencode(buf: *mut i32, len: isize, options: i32) -> isize;
    fn utf8proc_decompose_char(
        point: i32,
        buf: *mut i32,
        size: isize,
        options: i32,
        last_boundclass: *mut i32,
    ) -> isize;
    fn catj_unicode_properties(point: i32) -> u32;
}

fn map(input: &[u8], options: i32) -> Option<Vec<u8>> {
    if input.is_ascii() {
        return Some(input.to_vec());
    }
    let options = options | STABLE;
    // Query the exact scalar count with a null pointer. No short buffer
    // is passed to the C implementation, even for large decompositions.
    let len = unsafe {
        utf8proc_decompose(
            input.as_ptr(),
            input.len() as isize,
            std::ptr::null_mut(),
            0,
            options,
        )
    };
    let required = usize::try_from(len).ok()?;
    // Reserve one extra word for reencode's terminating zero byte.
    let mut storage = [0_i32; 129];
    let mut heap;
    let buf = if required < storage.len() {
        &mut storage[..]
    } else {
        heap = vec![0; required.checked_add(1)?];
        &mut heap
    };
    let count = unsafe {
        utf8proc_decompose(
            input.as_ptr(),
            input.len() as isize,
            buf.as_mut_ptr(),
            len,
            options,
        )
    };
    if count != len {
        return None;
    }
    let written = unsafe { utf8proc_reencode(buf.as_mut_ptr(), len, options) };
    let n = usize::try_from(written).ok()?;
    if n > len as usize * 4 {
        return None;
    }
    // The first n bytes are initialized UTF-8, possibly including embedded NULs.
    Some(unsafe { std::slice::from_raw_parts(buf.as_ptr().cast(), n) }.to_vec())
}

// These NFC starters cannot compose with each other. Check the entire
// string so a trailing mark (e.g. U+3099) can still modify its starter.
fn unchanged(c: char, reading: bool) -> bool {
    matches!(
        c,
        '\0'..='\x7f' | '、' | '。' | '々' | 'ぁ'..='ゖ' | '・' | 'ー' | '\u{4e00}'..='\u{9fff}'
    ) || (!reading && matches!(c, 'ァ'..='ヶ'))
}

pub(crate) fn normalize(input: &[u8], reading: bool) -> Option<Vec<u8>> {
    if input.is_ascii() {
        return Some(input.to_vec());
    }
    let text = str::from_utf8(input).ok()?;
    if text.chars().all(|c| unchanged(c, reading)) {
        return Some(input.to_vec());
    }
    normalize_with_utf8proc(text, reading)
}

fn normalize_with_utf8proc(text: &str, reading: bool) -> Option<Vec<u8>> {
    let input = text.as_bytes();
    if !reading {
        return map(input, COMPOSE);
    }
    // Compatibility folding is restricted to runs of half-width kana.
    let mut wide = Vec::new();
    let mut copied = 0;
    let mut chars = text.char_indices().peekable();
    while let Some((start, ch)) = chars.next() {
        if ('\u{ff66}'..='\u{ff9f}').contains(&ch) {
            while chars
                .next_if(|&(_, c)| ('\u{ff66}'..='\u{ff9f}').contains(&c))
                .is_some()
            {}
            let end = chars.peek().map_or(input.len(), |&(i, _)| i);
            wide.extend_from_slice(&input[copied..start]);
            wide.extend(map(&input[start..end], COMPAT | COMPOSE)?);
            copied = end;
        }
    }
    let source = if copied == 0 {
        input
    } else {
        wide.extend_from_slice(&input[copied..]);
        &wide
    };
    let nfd = map(source, DECOMPOSE)?;
    let mut folded = String::with_capacity(nfd.len());
    for c in str::from_utf8(&nfd).ok()?.chars() {
        folded.push(match c {
            'ァ'..='ヶ' | 'ヽ'..='ヾ' => char::from_u32(c as u32 - 0x60)?,
            _ => c,
        });
    }
    map(folded.as_bytes(), COMPOSE)
}

pub(crate) fn bounded_feature(input: &[u8]) -> Option<Vec<u8>> {
    fn bounded(s: &[u8]) -> bool {
        !s.is_empty()
            && s.len() <= 4 * 128
            && str::from_utf8(s).is_ok_and(|text| text.chars().count() <= 128)
    }
    if !bounded(input) {
        return None;
    }
    normalize(input, true).filter(|v| bounded(v))
}

fn count_marks(run: &mut usize, flags: u32) -> Option<()> {
    *run = if flags & 1 == 0 { 0 } else { *run + 1 };
    (*run <= 64).then_some(())
}

// Decompose one scalar without running the canonical ordering pass. The
// full-string utf8proc_decompose would already have done the expensive work.
fn count_decomposed_marks(run: &mut usize, c: char, flags: u32) -> Option<()> {
    if flags & 2 == 0 {
        // Algorithmic Hangul decomposition also consists entirely of starters.
        return count_marks(run, flags);
    }
    let mut points = [0; 8];
    let n = unsafe {
        utf8proc_decompose_char(
            c as i32,
            points.as_mut_ptr(),
            points.len() as isize,
            STABLE | DECOMPOSE,
            std::ptr::null_mut(),
        )
    };
    for &point in points.get(..usize::try_from(n).ok()?)? {
        count_marks(run, unsafe { catj_unicode_properties(point) })?;
    }
    Some(())
}

// Normalize only spans whose canonical form can change. An independent
// starter belongs with any later combining marks. Merge nearby spans so
// dense text does not cause repeated allocations.
fn history(input: &[u8]) -> Option<Vec<u8>> {
    if input.is_ascii() {
        return Some(input.to_vec());
    }
    let mut result = Vec::new();
    let (mut starter, mut copied, mut begin, mut end) = (0, 0, 0, 0);
    let (mut marks, mut decomposed_marks) = (0, 0);
    let mut flush = |copied: usize, begin: usize, end: usize| {
        if result.is_empty() {
            result.reserve(input.len());
        }
        result.extend_from_slice(&input[copied..begin]);
        result.extend(map(&input[begin..end], COMPOSE)?);
        Some(end)
    };
    for (offset, c) in str::from_utf8(input).ok()?.char_indices() {
        let flags = if c.is_ascii() {
            0
        } else {
            unsafe { catj_unicode_properties(c as i32) }
        };
        // Include marks of class zero in the canonical ordering work limit.
        count_marks(&mut marks, flags)?;
        count_decomposed_marks(&mut decomposed_marks, c, flags)?;
        // Hangul V/T jamo compose algorithmically outside the pair table.
        if flags & 14 == 0 && !matches!(c, '\u{1161}'..='\u{1175}' | '\u{11a8}'..='\u{11c2}') {
            starter = offset;
            continue;
        }
        if end == 0 || starter.saturating_sub(end) > 32 {
            if end != 0 {
                copied = flush(copied, begin, end)?;
            }
            begin = starter;
        }
        end = offset + c.len_utf8();
    }
    if end != 0 {
        copied = flush(copied, begin, end)?;
    }
    result.extend_from_slice(&input[copied..]);
    Some(result)
}

#[no_mangle]
unsafe extern "C" fn catj_normalize(
    input: Bytes,
    kind: u8,
    out: *mut c_void,
    emit: extern "C" fn(*mut c_void, Bytes),
) {
    guard((), || {
        let text = input.as_slice();
        let value = match kind {
            0 | 1 => normalize(text, kind == 1),
            2 => bounded_feature(text),
            3 => history(text),
            _ => None,
        };
        if let Some(bytes) = value {
            emit(out, bytes.as_slice().into());
        }
    });
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn unchanged_scalars_match_utf8proc() {
        for reading in [false, true] {
            let mut buf = [0; 4];
            for c in '\0'..=char::MAX {
                if unchanged(c, reading) {
                    let text = c.encode_utf8(&mut buf);
                    assert_eq!(
                        normalize(text.as_bytes(), reading),
                        normalize_with_utf8proc(text, reading),
                        "U+{:04X}, reading={reading}",
                        c as u32
                    );
                }
            }
        }
    }

    #[test]
    fn mixed_normalization_matches_utf8proc() {
        for reading in [false, true] {
            for text in [
                "ABC\0日本語、時々ぱーてぃー。",
                "ぁゖァヶ\u{4e00}\u{9fff}",
                "か\u{3099}は\u{309a}カ\u{3099}",
                "\u{3099}が\u{0327}\u{309a}漢",
                "A\u{030a}あｶﾞヷヾー",
                "字\u{f900}\u{1100}\u{1161}\u{11a8}字",
            ] {
                assert_eq!(
                    normalize(text.as_bytes(), reading),
                    normalize_with_utf8proc(text, reading),
                    "{text:?}, reading={reading}"
                );
            }
            assert!(normalize(&[b'A', 0xe3, 0x81], reading).is_none());
        }
    }

    #[test]
    fn reading_and_surface_are_distinct() {
        let input = "Ａ①ｶﾞガカ\u{3099}ヾ\0".as_bytes();
        assert_eq!(normalize(input, true).unwrap(), "Ａ①がががゞ\0".as_bytes());
        assert_eq!(normalize(input, false).unwrap(), "Ａ①ｶﾞガガヾ\0".as_bytes());
        assert!(bounded_feature(&[0xff]).is_none());
        assert!(bounded_feature(&[b'a'; 129]).is_none());
        assert!(bounded_feature("あ".repeat(128).as_bytes()).is_some());
    }

    #[test]
    fn counts_marks_from_canonical_decomposition_before_ordering() {
        let marks = "\u{0344}".repeat(32);
        let stress = format!("x{marks}{}", "\u{0f73}".repeat(32)).repeat(203);
        assert_eq!(stress.len(), 32683);
        assert!(history(stress.as_bytes()).is_none());
        assert!(history(format!("é{marks}").as_bytes()).is_none());
        for text in [
            format!("x{marks}"),
            "か\u{3099}é\u{327}한글\u{09c7}\u{09be}\u{0f73}".into(),
        ] {
            let expected = normalize(text.as_bytes(), false).unwrap();
            assert_eq!(history(text.as_bytes()).unwrap(), expected);
        }
    }

    #[test]
    fn boundaries_and_limits() {
        for n in [0, 1, 31, 32, 33, 512] {
            let text = format!(
                "A\u{301}{}カ\u{3099}각\u{1100}\u{1161}\u{11a8}{}",
                "x".repeat(n),
                "é".repeat(n)
            );
            assert_eq!(
                history(text.as_bytes()).unwrap(),
                normalize(text.as_bytes(), false).unwrap()
            );
        }
        assert!(history("\u{034f}".repeat(64).as_bytes()).is_some());
        assert!(history("\u{034f}".repeat(65).as_bytes()).is_none());
        assert!(history(&[0x80]).is_none());
    }
}
