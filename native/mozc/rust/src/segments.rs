//! Learn only complete Mozc results. Borrow the accepted reading and surface,
//! using offsets instead of joining token strings, including embedded NULs.
use crate::{correction::MAX_FIELD, guard, Bytes, SegmentView};
use std::ffi::c_void;

const LIMIT: usize = 32;

#[repr(C)]
struct Token {
    reading: Bytes,
    value: Bytes,
    left: bool,
    right: bool,
}

fn valid(s: &[u8]) -> bool {
    (1..=MAX_FIELD).contains(&s.len())
}

#[no_mangle]
unsafe extern "C" fn catj_single_segment(result: SegmentView, token: *const Token) -> bool {
    guard(false, || {
        let key = result.reading.as_slice();
        let value = result.value.as_slice();
        if !valid(key) || !valid(value) {
            return false;
        }
        let Some(t) = token.as_ref() else { return true };
        key == t.reading.as_slice()
            && value == t.value.as_slice()
            && ((t.left && t.right) || (!t.left && !t.right && key == value))
    })
}

// Byte matching is incremental. Invalid or partial input never exposes a
// prefix to the caller, even when a later token fails a POS boundary check.
fn extract<'a>(
    reading: &'a [u8],
    value: &'a [u8],
    tokens: impl Iterator<Item = (&'a [u8], &'a [u8], bool, bool)>,
    out: &mut [(usize, usize); LIMIT],
) -> Option<usize> {
    let (mut key, mut text, mut n, mut inside) = (0, 0, 0, false);
    let mut start = (0, 0);
    for (r, v, left, right) in tokens {
        if left {
            if inside || n == LIMIT {
                return None;
            }
            start = (key, text);
            inside = true;
        }
        if !inside || !reading[key..].starts_with(r) || !value[text..].starts_with(v) {
            return None;
        }
        key += r.len();
        text += v.len();
        if key - start.0 > MAX_FIELD || text - start.1 > MAX_FIELD {
            return None;
        }
        if right {
            if key == start.0 || text == start.1 {
                return None;
            }
            out[n] = (key, text);
            n += 1;
            inside = false;
        }
    }
    (!inside && key == reading.len() && text == value.len()).then_some(n)
}

#[no_mangle]
unsafe extern "C" fn catj_segments(
    result: SegmentView,
    count: usize,
    source: *const c_void,
    at: extern "C" fn(*const c_void, usize) -> Token,
    output: *mut c_void,
    emit: extern "C" fn(*mut c_void, *const SegmentView, usize),
) {
    guard((), || {
        if count <= 1 {
            return;
        }
        let key = result.reading.as_slice();
        let value = result.value.as_slice();
        let mut ends = [(0, 0); LIMIT];
        let tokens = (0..count).map(|i| {
            let t = at(source, i);
            // The Result and all token strings stay live until this call returns.
            (
                crate::slice(t.reading.data, t.reading.len),
                crate::slice(t.value.data, t.value.len),
                t.left,
                t.right,
            )
        });
        let Some(n) = extract(key, value, tokens, &mut ends) else {
            return;
        };
        let mut views = [result; LIMIT];
        let (mut r, mut v) = (0, 0);
        for (slot, &(a, b)) in views[..n].iter_mut().zip(&ends) {
            *slot = SegmentView {
                reading: key[r..a].into(),
                value: value[v..b].into(),
            };
            (r, v) = (a, b);
        }
        emit(output, views.as_ptr(), n);
    });
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn boundaries_must_cover_the_complete_result() {
        let mut ends = [(0, 0); LIMIT];
        let token = |left, right| (&b"a"[..], &b"b"[..], left, right);
        let parts = [token(true, false), token(false, true), token(true, true)];
        assert_eq!(
            extract(b"aaa", b"bbb", parts.into_iter(), &mut ends),
            Some(2)
        );
        assert_eq!(&ends[..2], &[(2, 2), (3, 3)]);
        assert!(extract(b"aaaa", b"bbb", parts.into_iter(), &mut ends).is_none());
        assert!(extract(
            b"aaa",
            b"bbb",
            [token(true, false); 3].into_iter(),
            &mut ends
        )
        .is_none());
        for n in [32, 33] {
            assert_eq!(
                extract(
                    &vec![b'a'; n],
                    &vec![b'b'; n],
                    std::iter::repeat_n(token(true, true), n),
                    &mut ends
                ),
                (n <= 32).then_some(n)
            );
        }
    }
}
