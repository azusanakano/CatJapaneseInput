//! Allocation-free TSF policy. The same code runs in x86 and x64 hosts.
//! Only the caller's fixed-size state survives a call. Document and field
//! identities are opaque numbers, never dereferenced by Rust.
#![cfg_attr(not(test), no_std)]

mod scope;

#[cfg(not(test))]
#[panic_handler]
fn panic(_: &core::panic::PanicInfo) -> ! {
    // Never unwind into a host process through the C ABI.
    extern "C" {
        fn abort() -> !;
    }
    unsafe { abort() }
}

#[repr(C)]
#[derive(Default)]
struct Window {
    average: i64,
    level: u32,
}

#[no_mangle]
extern "C" fn catj_tip_read_limit(w: &Window) -> i32 {
    match w.level {
        0 => 256,
        1 => 64,
        _ => 20,
    }
}

#[no_mangle]
extern "C" fn catj_tip_record(w: &mut Window, elapsed: i64) {
    w.average = w.average.saturating_mul(2).saturating_add(elapsed) / 3;
    if w.average > 12_000 && w.level < 2 {
        w.level += 1;
        w.average = 0;
    } else if w.average < 2_000 {
        w.level = w.level.saturating_sub(1);
    }
}

const MAX: usize = 768;
#[repr(C)]
struct Suffix {
    document: usize,
    field: usize,
    end: i32,
    len: u16,
    clipped: bool,
    text: [u8; MAX],
}

#[no_mangle]
extern "C" fn catj_tip_at(s: &Suffix, doc: usize, field: usize, start: i32) -> bool {
    s.document == doc && s.field == field && s.end == start && s.len != 0
}

#[no_mangle]
unsafe extern "C" fn catj_tip_append(
    s: &mut Suffix,
    doc: usize,
    field: usize,
    start: i32,
    end: i32,
    ptr: *const u8,
    len: usize,
) {
    if doc == 0 || field == 0 || start < 0 || end <= start || len == 0 || ptr.is_null() {
        s.len = 0;
        s.clipped = false;
        s.text.fill(0);
        return;
    }
    if !catj_tip_at(s, doc, field, start) {
        s.len = 0;
        s.clipped = start != 0;
    }
    let take = len.min(MAX);
    let old = usize::from(s.len).min(MAX);
    let keep = old.min(MAX - take);
    s.clipped |= take < len || keep < old;
    s.document = doc;
    s.field = field;
    s.end = end;
    s.text.copy_within(old - keep..old, 0);
    // The caller provides a live, non-overlapping string for this call.
    s.text[keep..keep + take]
        .copy_from_slice(unsafe { core::slice::from_raw_parts(ptr.add(len - take), take) });
    let used = keep + take;
    let first = s.text[..used]
        .iter()
        .take_while(|b| **b & 0xc0 == 0x80)
        .count();
    s.text.copy_within(first..used, 0);
    s.len = (used - first) as u16;
    s.text[used - first..].fill(0);
}

#[repr(C)]
#[derive(Clone, Copy, Default, Debug)]
struct Span {
    start: i32,
    end: i32,
}

impl Span {
    fn contains(self, other: Self) -> bool {
        self.start <= other.start && other.start <= other.end && other.end <= self.end
    }
}

#[repr(u8)]
#[derive(Clone, Copy, Default, PartialEq)]
enum Phase {
    #[default]
    Original,
    Selected,
    Deleted,
    Composing,
}

#[repr(C)]
#[derive(Default)]
struct Retype {
    document: usize,
    field: usize,
    id: u64,
    remaining: Span,
    original_end: i32,
    replacement_start: i32,
    tail: i32,
    phase: Phase,
    pending: bool,
    suffix_only: bool,
}

#[no_mangle]
extern "C" fn catj_tip_matches(t: &Retype, doc: usize, field: usize) -> bool {
    t.id != 0 && doc == t.document && field == t.field
}

#[no_mangle]
extern "C" fn catj_tip_commit(
    t: &mut Retype,
    doc: usize,
    field: usize,
    span: Span,
    end: i32,
    id: u64,
    offset: &mut u32,
) -> u64 {
    *offset = 0;
    if doc == 0
        || field == 0
        || id == 0
        || span.start < 0
        || span.start >= span.end
        || span.end > end
    {
        *t = Retype::default();
        return 0;
    }
    // The unchanged tail proves that the previous selection was replaced.
    let tail = end - span.end;
    let previous = if catj_tip_matches(t, doc, field)
        && t.phase != Phase::Original
        && span.start == t.replacement_start
        && t.tail == tail
    {
        *offset = (span.start - t.remaining.start) as u32;
        t.id
    } else {
        0
    };
    *t = Retype {
        document: doc,
        field,
        id,
        remaining: span,
        original_end: span.end,
        tail,
        pending: true,
        suffix_only: true,
        ..Retype::default()
    };
    previous
}

impl Retype {
    fn observe(
        &mut self,
        own: bool,
        document_end: i32,
        selection: Span,
        change: Option<Span>,
        composition: Option<Span>,
    ) -> bool {
        let commit = core::mem::take(&mut self.pending) && own;
        if document_end < self.tail
            || !(Span {
                start: 0,
                end: document_end,
            })
            .contains(selection)
        {
            return false;
        }
        let end = document_end - self.tail;
        if commit
            && end == self.remaining.end
            && selection.start == end
            && selection.end == end
            && change.is_none_or(|c| self.remaining.contains(c))
        {
            return true;
        }
        if let Some(range) = composition.filter(|_| own) {
            if self.phase == Phase::Original
                || range.start != self.replacement_start
                || range.end != end
                || !range.contains(selection)
                || change.is_some_and(|c| !range.contains(c))
            {
                return false;
            }
            self.phase = Phase::Composing;
            return true;
        }
        if self.phase == Phase::Composing {
            return false;
        }
        if let Some(c) = change {
            // Require a collapsed change and a shorter document. Pasting or
            // deleting outside the original range invalidates the association.
            if own
                || end < self.remaining.start
                || end >= self.remaining.end
                || c.start != c.end
                || selection.start != c.start
                || selection.end != c.end
                || c.start < self.remaining.start
                || c.start > end
            {
                return false;
            }
            self.suffix_only &= c.start == end;
            self.remaining.end = end;
        } else if end != self.remaining.end
            || !self.remaining.contains(selection)
            || (self.phase == Phase::Deleted && selection.end != end)
        {
            return false;
        }
        self.phase = if end == self.remaining.start
            || (self.suffix_only
                && end < self.original_end
                && selection.start == end
                && selection.end == end)
        {
            self.replacement_start = end;
            Phase::Deleted
        } else if selection.end == end
            && selection.start < end
            && (selection.start == self.remaining.start || self.suffix_only)
        {
            self.replacement_start = selection.start;
            Phase::Selected
        } else {
            Phase::Original
        };
        true
    }
}

#[no_mangle]
unsafe extern "C" fn catj_tip_observe(
    t: &mut Retype,
    own: bool,
    end: i32,
    sel: Span,
    change: *const Span,
    composition: *const Span,
) {
    if t.id != 0
        && !t.observe(
            own,
            end,
            sel,
            change.as_ref().copied(),
            composition.as_ref().copied(),
        )
    {
        *t = Retype::default();
    }
}

// The host supplies native RECT values and a GDI DIB. Keep Windows
// handles, font selection and DPI conversion on the calling side.
#[repr(C)]
#[derive(Clone, Copy)]
struct Rect {
    left: i32,
    top: i32,
    right: i32,
    bottom: i32,
}

#[no_mangle]
unsafe extern "C" fn catj_tip_origin(
    work: &Rect,
    editor: &Rect,
    caret: *const Rect,
    width: i32,
    height: i32,
    gap: i32,
    x: &mut i32,
    y: &mut i32,
) {
    let max_left = work.right.saturating_sub(width).max(work.left);
    let max_top = work.bottom.saturating_sub(height).max(work.top);
    let mut left = editor.right.saturating_sub(width).saturating_sub(gap);
    let mut top = editor.top.saturating_add(gap);
    if let Some(c) = caret.as_ref() {
        left = c.left.saturating_add(gap);
        if left > max_left {
            left = c.left.saturating_sub(gap).saturating_sub(width);
        }
        top = c.top.saturating_sub(gap).saturating_sub(height);
        if top < work.top {
            top = c.bottom.saturating_add(gap);
        }
    }
    *x = left.clamp(work.left, max_left);
    *y = top.clamp(work.top, max_top);
}

#[no_mangle]
unsafe extern "C" fn catj_tip_colors(
    data: *mut u32,
    count: usize,
    background: u32,
    foreground: u32,
    opacity: u8,
) {
    if count == 0 || data.is_null() || count > isize::MAX as usize / 4 {
        return;
    }
    let mut shades = [0u32; 256];
    for (i, shade) in shades.iter_mut().enumerate() {
        let coverage = i as u32;
        let paper = (u32::from(opacity) * (255 - coverage) + 127) / 255;
        let channel = |shift: u32| {
            let ink = (foreground >> shift) & 255;
            let bg = (background >> shift) & 255;
            (ink * coverage + bg * paper + 127) / 255
        };
        *shade = ((coverage + paper) << 24) | (channel(0) << 16) | (channel(8) << 8) | channel(16);
    }
    for p in core::slice::from_raw_parts_mut(data, count) {
        let coverage = ((*p & 255) + ((*p >> 8) & 255) + ((*p >> 16) & 255)) / 3;
        *p = shades[coverage as usize];
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn preview_is_clamped_and_avoids_the_caret() {
        let work = Rect {
            left: 0,
            top: 0,
            right: 1000,
            bottom: 800,
        };
        let caret = Rect {
            left: 995,
            top: 10,
            right: 995,
            bottom: 30,
        };
        let (mut x, mut y) = (0, 0);
        unsafe { catj_tip_origin(&work, &work, &caret, 300, 80, 8, &mut x, &mut y) };
        assert_eq!((x, y), (687, 38));
        unsafe { catj_tip_origin(&work, &work, core::ptr::null(), 300, 80, 12, &mut x, &mut y) };
        assert_eq!((x, y), (688, 12));
    }
    #[test]
    fn mask_keeps_premultiplied_channels() {
        let mut pixels = [0, 0xffffff, 0x00ff00];
        unsafe { catj_tip_colors(pixels.as_mut_ptr(), 3, 0x0000ff, 0xff0000, 153) };
        assert_eq!(pixels, [0x99990000, 0xff0000ff, 0xbb660055]);
    }
    #[test]
    fn retyping_preserves_only_an_uninterrupted_suffix() {
        let mut t = Retype::default();
        let mut offset = 0;
        catj_tip_commit(&mut t, 1, 2, Span { start: 3, end: 8 }, 10, 45, &mut offset);
        let cursor = Span { start: 6, end: 6 };
        assert!(t.observe(false, 8, cursor, Some(cursor), None));
        assert_eq!(
            catj_tip_commit(&mut t, 1, 2, Span { start: 6, end: 7 }, 9, 46, &mut offset),
            45
        );
        assert_eq!(offset, 3);
        assert!(!t.observe(false, 9, cursor, Some(cursor), None));
    }
}
