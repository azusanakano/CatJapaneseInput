//! IBus supplies UTF-8 and Unicode scalar offsets. Mozc's Catj fields contain
//! UTF-16LE and count UTF-16 code units. Edits must match on both sides.
use crate::{guard, Bytes};
use std::ffi::c_void;

const LEFT: usize = 1024;
const RIGHT: usize = 512;
const MAX_SURROUNDING: usize = 4 * 1024 * 1024;

fn byte_count(chars: impl Iterator<Item = char>, mut budget: usize) -> usize {
    chars
        .map_while(|ch| {
            budget = budget.checked_sub(ch.len_utf16())?;
            Some(ch.len_utf8())
        })
        .sum()
}

fn left(text: &str, budget: usize) -> &str {
    &text[text.len() - byte_count(text.chars().rev(), budget)..]
}

fn utf16le(text: &str) -> Vec<u8> {
    text.encode_utf16().flat_map(u16::to_le_bytes).collect()
}

#[derive(Default, PartialEq, Eq)]
struct Window {
    before: String,
    after: String,
    prefix_bytes: usize,
    suffix_bytes: usize,
}

impl Window {
    fn at(text: &[u8], cursor: u32, anchor: u32) -> Option<Self> {
        if cursor != anchor || text.len() > MAX_SURROUNDING {
            return None;
        }
        let text = std::str::from_utf8(text).ok()?;
        let mut chars = text.chars();
        if cursor > 0 {
            chars.nth(cursor as usize - 1)?;
        }
        let suffix = chars.as_str();
        let prefix = &text[..text.len() - suffix.len()];
        let before = left(prefix, LEFT);
        let after = &suffix[..byte_count(suffix.chars(), RIGHT)];
        Some(Self {
            before: before.to_owned(),
            after: after.to_owned(),
            prefix_bytes: prefix.len(),
            suffix_bytes: suffix.len(),
        })
    }

    fn left_clipped(&self) -> bool {
        self.before.len() < self.prefix_bytes
    }

    fn right_clipped(&self) -> bool {
        self.after.len() < self.suffix_bytes
    }

    fn inserted(&self, next: &Self, value: &str) -> bool {
        let Some(budget) = LEFT.checked_sub(value.encode_utf16().count()) else {
            return false;
        };
        // Clipping can make a duplicate notification indistinguishable from
        // inserting one more repeated character. Check the uncut byte counts
        // too, without retaining any additional text.
        self.prefix_bytes + value.len() == next.prefix_bytes
            && self.suffix_bytes == next.suffix_bytes
            && self.after == next.after
            && next.before.strip_suffix(value) == Some(left(&self.before, budget))
    }

    fn suffix_deleted(&self, next: &Self) -> Option<usize> {
        if self.left_clipped()
            || self.right_clipped()
            || next.left_clipped()
            || next.right_clipped()
            || self.after != next.after
        {
            return None;
        }
        self.before.strip_prefix(&next.before).map(str::len)
    }
}

struct Insertion {
    id: u64,
    value: String,
}

struct Confirmed {
    id: u64,
    remaining: usize,
    shortened: bool,
}

struct Ack {
    commit: Insertion,
    replaced_id: u64,
    offset: u32,
    new_run: bool,
}

#[derive(Default)]
struct Context {
    revision: u32,
    document: u32,
    ordinary: bool,
    can_read: bool,
    window: Option<Window>,
    pending: Option<Insertion>,
    last: Option<Confirmed>,
    continuing: bool,
}

impl Context {
    fn invalidate(&mut self) {
        self.document = self.document.wrapping_add(1);
        self.window = None;
        self.pending = None;
        self.last = None;
        self.continuing = false;
    }

    fn reset(&mut self) {
        self.invalidate();
        self.revision = self.revision.wrapping_add(1) & 0x7fff_ffff;
        self.ordinary = false;
        self.can_read = false;
    }

    fn set_field(&mut self, private: bool, supported: bool) -> bool {
        let ordinary = !private;
        let can_read = ordinary && supported;
        if self.ordinary == ordinary && self.can_read == can_read {
            return false;
        }
        self.reset();
        self.ordinary = ordinary;
        self.can_read = can_read;
        can_read
    }

    fn expect(&mut self, id: u64, value: &[u8]) {
        let value = std::str::from_utf8(value)
            .ok()
            .filter(|v| !v.is_empty() && v.len() <= 3 * LEFT);
        if self.can_read && self.window.is_some() && self.pending.is_none() && id != 0 {
            if let Some(value) = value {
                self.pending = Some(Insertion {
                    id,
                    value: value.to_owned(),
                });
                return;
            }
        }
        self.invalidate();
    }

    fn update(&mut self, text: &[u8], cursor: u32, anchor: u32) -> Option<Ack> {
        if !self.can_read {
            return None;
        }
        let Some(next) = Window::at(text, cursor, anchor) else {
            self.invalidate();
            return None;
        };
        let previous = self.window.replace(next);
        let next = self.window.as_ref()?;
        let pending = self.pending.take();
        match (previous, pending) {
            (Some(prev), Some(commit)) if prev.inserted(next, &commit.value) => {
                let (replaced_id, offset) = self
                    .last
                    .as_ref()
                    .filter(|last| last.shortened)
                    .map(|last| {
                        let kept = &prev.before[prev.before.len() - last.remaining..];
                        (last.id, kept.encode_utf16().count() as u32)
                    })
                    .unwrap_or_default();
                self.last = Some(Confirmed {
                    id: commit.id,
                    remaining: commit.value.len(),
                    shortened: false,
                });
                return Some(Ack {
                    commit,
                    replaced_id,
                    offset,
                    new_run: !std::mem::replace(&mut self.continuing, true),
                });
            }
            (Some(prev), None) => {
                if prev == *next {
                    return None;
                }
                // Cursor movement changes the right side. Only a deletion
                // within the last verified insertion permits a correction.
                self.last = self.last.take().and_then(|mut last| {
                    let deleted = prev.suffix_deleted(next)?;
                    last.remaining = last.remaining.checked_sub(deleted)?;
                    last.shortened = true;
                    Some(last)
                });
            }
            (None, None) if next.before.is_empty() && next.after.is_empty() => return None,
            _ => self.last = None,
        }
        self.document = self.document.wrapping_add(1);
        self.continuing = false;
        None
    }
}

// The client owns this opaque handle on the IBus thread. Calls are serial.
// Callback arguments borrow local storage only until the callback returns.
#[repr(C)]
struct Snapshot {
    revision: u32,
    document: u32,
    private: bool,
    available: bool,
    left_clipped: bool,
    right_clipped: bool,
    before: Bytes,
    after: Bytes,
}

#[repr(C)]
struct Confirmation {
    revision: u32,
    document: u32,
    id: u64,
    replaced: u64,
    offset: u32,
    new_run: bool,
    text: Bytes,
}

#[no_mangle]
extern "C" fn catj_ibus_new() -> *mut Context {
    guard(std::ptr::null_mut(), || Box::into_raw(Box::default()))
}

#[no_mangle]
unsafe extern "C" fn catj_ibus_drop(context: *mut Context) {
    if !context.is_null() {
        drop(unsafe { Box::from_raw(context) });
    }
}

#[no_mangle]
extern "C" fn catj_ibus_reset(context: &mut Context) {
    context.reset();
}

#[no_mangle]
extern "C" fn catj_ibus_field(context: &mut Context, private: bool, supported: bool) -> bool {
    context.set_field(private, supported)
}

#[no_mangle]
extern "C" fn catj_ibus_private(context: &Context) -> bool {
    !context.ordinary
}

#[no_mangle]
extern "C" fn catj_ibus_readable(context: &Context) -> bool {
    context.can_read
}

#[no_mangle]
unsafe extern "C" fn catj_ibus_expect(context: &mut Context, id: u64, value: Bytes) {
    if !guard(false, || {
        context.expect(id, unsafe { value.as_slice() });
        true
    }) {
        context.invalidate();
    }
}

#[no_mangle]
extern "C" fn catj_ibus_snapshot(
    context: &Context,
    conversion: bool,
    out: *mut c_void,
    emit: extern "C" fn(*mut c_void, &Snapshot),
) {
    guard((), || {
        let window = context
            .window
            .as_ref()
            .filter(|_| conversion && context.can_read && context.pending.is_none());
        let before = window.map(|w| utf16le(&w.before)).unwrap_or_default();
        let after = window.map(|w| utf16le(&w.after)).unwrap_or_default();
        emit(
            out,
            &Snapshot {
                revision: context.revision,
                document: context.document,
                private: !context.ordinary,
                available: window.is_some(),
                left_clipped: window.is_some_and(Window::left_clipped),
                right_clipped: window.is_some_and(Window::right_clipped),
                before: before.as_slice().into(),
                after: after.as_slice().into(),
            },
        );
    });
}

#[no_mangle]
unsafe extern "C" fn catj_ibus_update(
    context: &mut Context,
    text: Bytes,
    cursor: u32,
    anchor: u32,
    out: *mut c_void,
    emit: extern "C" fn(*mut c_void, &Confirmation),
) {
    if !guard(false, || {
        if let Some(ack) = context.update(unsafe { text.as_slice() }, cursor, anchor) {
            emit(
                out,
                &Confirmation {
                    revision: context.revision,
                    document: context.document,
                    id: ack.commit.id,
                    replaced: ack.replaced_id,
                    offset: ack.offset,
                    new_run: ack.new_run,
                    text: ack.commit.value.as_bytes().into(),
                },
            );
        }
        true
    }) {
        context.invalidate();
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn scalar_cursor_and_clipping_keep_whole_surrogates() {
        let text = format!("😀{}😀", "x".repeat(LEFT + RIGHT - 2));
        let w = Window::at(text.as_bytes(), 1024, 1024).unwrap();
        assert!(w.left_clipped() && w.right_clipped());
        assert_eq!((w.before.len(), w.after.len()), (1023, 511));
        assert_eq!(utf16le("😀箸"), [61, 216, 0, 222, 184, 123]);
        assert!(Window::at(&[0x80], 0, 0).is_none());
        assert!(Window::at("猫".as_bytes(), 2, 2).is_none());
        assert!(Window::at(b"a", 0, 1).is_none());
    }

    #[test]
    fn verification_requires_an_uninterrupted_edit_and_the_same_suffix() {
        let mut c = Context::default();
        assert!(c.set_field(false, true));
        c.update(b"ab", 1, 1);
        c.expect(7, "😀橋".as_bytes());
        assert!(c.update("a😀橋b".as_bytes(), 3, 3).unwrap().new_run);
        c.update("a😀b".as_bytes(), 2, 2);
        c.expect(8, "箸".as_bytes());
        let ack = c.update("a😀箸b".as_bytes(), 3, 3).unwrap();
        assert_eq!((ack.replaced_id, ack.offset), (7, 2));
        c.expect(9, b"x");
        assert!(c.update("a😀箸xc".as_bytes(), 4, 4).is_none());
        assert!(c.update("a😀箸xb".as_bytes(), 4, 4).is_none());
    }

    #[test]
    fn clipping_an_insertion_keeps_its_suffix_but_prevents_ambiguous_retyping() {
        let mut c = Context::default();
        c.set_field(false, true);
        let before = "a".repeat(LEFT);
        c.update(before.as_bytes(), 1024, 1024);
        c.expect(1, "橋".as_bytes());
        let inserted = format!("{before}橋");
        assert!(c.update(inserted.as_bytes(), 1025, 1025).is_some());
        c.update(before.as_bytes(), 1024, 1024);
        c.expect(2, "箸".as_bytes());
        let next = format!("{before}箸");
        let ack = c.update(next.as_bytes(), 1025, 1025).unwrap();
        assert_eq!(ack.replaced_id, 0);
        assert!(ack.new_run);
    }

    #[test]
    fn a_duplicate_clipped_window_is_not_proof_of_an_insertion() {
        let mut c = Context::default();
        c.set_field(false, true);
        let text = "あ".repeat(LEFT + 1);
        let cursor = (LEFT + 1) as u32;
        c.update(text.as_bytes(), cursor, cursor);
        c.expect(11, "あ".as_bytes());
        assert!(c.update(text.as_bytes(), cursor, cursor).is_none());
        let inserted = format!("{text}あ");
        assert!(c
            .update(inserted.as_bytes(), cursor + 1, cursor + 1)
            .is_none());
        c.expect(12, "あ".as_bytes());
        let next = format!("{inserted}あ");
        assert_eq!(
            c.update(next.as_bytes(), cursor + 2, cursor + 2)
                .unwrap()
                .commit
                .id,
            12
        );
    }

    #[test]
    fn a_suffix_length_change_outside_the_clip_invalidates_a_confirmation() {
        let mut c = Context::default();
        c.set_field(false, true);
        let suffix = "a".repeat(RIGHT + 1);
        c.update(suffix.as_bytes(), 0, 0);
        c.expect(1, "猫".as_bytes());
        assert!(c.update(format!("猫{suffix}a").as_bytes(), 1, 1).is_none());
    }

    #[test]
    fn changing_privacy_or_focus_discards_pending_confirmations() {
        let mut c = Context::default();
        c.set_field(false, true);
        c.update(b"", 0, 0);
        c.expect(1, b"x");
        c.set_field(true, true);
        assert!(!c.can_read && c.window.is_none() && c.pending.is_none());
        c.set_field(false, true);
        assert!(c.update(b"x", 1, 1).is_none());
        c.expect(2, b"y");
        c.reset();
        assert!(c.update(b"xy", 2, 2).is_none());
    }
}
