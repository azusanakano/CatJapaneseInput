//! Per-session confirmation queue. The ACKs may arrive out of order.

use crate::correction::find_retyped_correction;
use crate::{guard, slice, Bytes, Correction, CorrectionView, Segment, SegmentView};
use std::borrow::Cow;
use std::collections::VecDeque;
use std::ffi::c_void;
use std::ptr;

// Match the bound on the TSF confirmation queue.
const MAX_PENDING: usize = 8;

#[derive(Clone, Copy, Default, PartialEq, Eq)]
struct Scope {
    generation: u64,
    revision: i32,
}

#[derive(Clone)]
struct Pending {
    id: u64,
    data: Payload,
    corrections: Vec<Correction>,
    starts_new_run: bool,
    confirmed: bool,
}

// A short, single-segment result typically repeats its surface as the whole
// commit. Keep just one copy. This variant fits in the space of two Vecs.
const INLINE_BYTES: usize = 40;

#[derive(Clone)]
enum Payload {
    Single {
        bytes: [u8; INLINE_BYTES],
        split: u8,
        len: u8,
    },
    General(Buffers),
}

impl Payload {
    #[inline]
    fn new<'a>(
        text: &[u8],
        mut segments: impl ExactSizeIterator<Item = (&'a [u8], &'a [u8])>,
        spare: &mut Buffers,
    ) -> Self {
        let first = segments.next();
        if let Some((reading, value)) = first {
            let len = reading.len() + value.len();
            if segments.len() == 0 && len <= INLINE_BYTES && text == value {
                let mut bytes = [0; INLINE_BYTES];
                bytes[..reading.len()].copy_from_slice(reading);
                bytes[reading.len()..len].copy_from_slice(value);
                return Self::Single {
                    bytes,
                    split: reading.len() as u8,
                    len: len as u8,
                };
            }
        }
        let mut buffers = std::mem::take(spare);
        buffers.text.extend_from_slice(text);
        buffers.segments.resize_with(
            usize::from(first.is_some()) + segments.len(),
            Segment::default,
        );
        for (dest, (reading, value)) in buffers
            .segments
            .iter_mut()
            .zip(first.into_iter().chain(segments))
        {
            dest.reading.extend_from_slice(reading);
            dest.value.extend_from_slice(value);
        }
        Self::General(buffers)
    }

    fn text(&self) -> &[u8] {
        match self {
            Self::Single { bytes, split, len } => &bytes[*split as usize..*len as usize],
            Self::General(buffers) => &buffers.text,
        }
    }

    // The correction engine needs owned segments only on a verified retype.
    fn segments(&self) -> Cow<'_, [Segment]> {
        match self {
            Self::Single { bytes, split, .. } => Cow::Owned(vec![Segment {
                reading: bytes[..*split as usize].to_vec(),
                value: self.text().to_vec(),
            }]),
            Self::General(buffers) => Cow::Borrowed(&buffers.segments),
        }
    }
}

// Keep one set of short, empty buffers per session. A confirmed commit lends
// its text after delivery, but its segments are still needed for retyping.
// Recycle those only when the *next* commit replaces them.
#[derive(Clone, Default)]
struct Buffers {
    text: Vec<u8>,
    segments: Vec<Segment>,
}

impl Buffers {
    fn recycle(&mut self, mut item: Buffers) {
        // Retain at most a small amount of scratch space after a large commit.
        const MAX_BYTES: usize = 1024;
        if item.segments.capacity() > 8
            || item.text.capacity()
                + item
                    .segments
                    .iter()
                    .map(|s| s.reading.capacity() + s.value.capacity())
                    .sum::<usize>()
                > MAX_BYTES
        {
            return;
        }
        fn empty(buf: &mut Vec<u8>) {
            buf.fill(0);
            buf.clear();
        }
        empty(&mut item.text);
        for segment in &mut item.segments {
            empty(&mut segment.reading);
            empty(&mut segment.value);
        }
        self.text = item.text;
        self.segments = item.segments;
    }
}

#[derive(Clone, Default)]
struct Tracker {
    scope: Scope,
    next_id: u64,
    pending: VecDeque<Pending>,
    previous_id: u64,
    previous: Option<Payload>,
    spare: Buffers,
    // At most one cleared explicit choice, never shared with pending ACKs.
    spare_choice: Vec<Correction>,
}

impl Tracker {
    fn reset(&mut self) {
        // Keep the sequence number so late ACKs cannot match a new record.
        self.pending = VecDeque::new();
        self.previous_id = 0;
        self.previous = None;
        self.spare = Buffers::default();
        self.spare_choice = Vec::new();
    }

    #[inline]
    fn prepare<'a>(
        &mut self,
        scope: Scope,
        text: &[u8],
        corrections: Vec<Correction>,
        segments: impl ExactSizeIterator<Item = (&'a [u8], &'a [u8])>,
    ) -> u64 {
        if self.scope != scope {
            self.reset();
            self.scope = scope;
        }
        if self.pending.len() == MAX_PENDING {
            self.pending.pop_front();
            self.pending[0].starts_new_run = true;
        }
        let data = Payload::new(text, segments, &mut self.spare);
        self.next_id = self.next_id.wrapping_add(1);
        self.pending.push_back(Pending {
            id: self.next_id,
            data,
            corrections,
            starts_new_run: false,
            confirmed: false,
        });
        self.next_id
    }

    fn confirm(
        &mut self,
        id: u64,
        scope: Scope,
        text: &[u8],
        starts_new_run: bool,
        replaced_id: u64,
        offset_utf16: u32,
    ) -> bool {
        if self.scope != scope {
            return false;
        }
        let Some(item) = self.pending.iter_mut().find(|item| item.id == id) else {
            return false;
        };
        if item.confirmed || item.data.text() != text {
            return false;
        }
        // Only infer a retype if the predecessor was drained before this ACK.
        if replaced_id != 0 && replaced_id == self.previous_id && id == replaced_id.wrapping_add(1)
        {
            if let Some(change) = self.previous.as_ref().and_then(|previous| {
                find_retyped_correction(
                    &previous.segments(),
                    &item.data.segments(),
                    offset_utf16 as usize,
                )
            }) {
                item.corrections.push(change);
            }
        }
        item.confirmed = true;
        item.starts_new_run |= starts_new_run;
        true
    }

    fn take_ready<R>(&mut self, skip_gaps: bool, emit: impl FnOnce(&Pending) -> R) -> Option<R> {
        if !self.pending.front()?.confirmed {
            if !skip_gaps {
                return None;
            }
            // Never discard an unconfirmed tail without a subsequent ACK.
            let next = self.pending.iter().position(|item| item.confirmed)?;
            self.pending.drain(..next);
            self.pending[0].starts_new_run = true;
        }
        let mut item = self.pending.pop_front()?;
        let result = emit(&item);
        let choice_capacity = item.corrections.capacity();
        if let [choice] = item.corrections.as_mut_slice() {
            let fields = [
                &mut choice.reading,
                &mut choice.rejected,
                &mut choice.accepted,
                &mut choice.preceding_reading,
                &mut choice.following_reading,
                &mut choice.original_head,
            ];
            if choice_capacity <= 4 && fields.iter().all(|f| f.capacity() <= 128) {
                for field in fields {
                    field.fill(0);
                    field.clear();
                }
                self.spare_choice = item.corrections;
            }
        }
        self.previous_id = item.id;
        let old = self.previous.replace(item.data);
        if let Some(Payload::General(current)) = &mut self.previous {
            self.spare.recycle(Buffers {
                text: std::mem::take(&mut current.text),
                segments: match old {
                    Some(Payload::General(old)) => old.segments,
                    _ => Vec::new(),
                },
            });
        }
        Some(result)
    }
}

// The C++ handle is exclusive to one session. All input spans expire on return.
#[no_mangle]
unsafe extern "C" fn catj_tracker_new(source: *const Tracker) -> *mut Tracker {
    guard(ptr::null_mut(), || {
        Box::into_raw(Box::new(source.as_ref().cloned().unwrap_or_default()))
    })
}

#[no_mangle]
unsafe extern "C" fn catj_tracker_free(tracker: *mut Tracker) {
    if !tracker.is_null() {
        drop(Box::from_raw(tracker));
    }
}

#[no_mangle]
unsafe extern "C" fn catj_tracker_reset(tracker: *mut Tracker) {
    if let Some(tracker) = tracker.as_mut() {
        tracker.reset();
    }
}

#[no_mangle]
unsafe extern "C" fn catj_tracker_prepare_one(
    tracker: *mut Tracker,
    generation: u64,
    revision: i32,
    text: Bytes,
    reading: Bytes,
    value: Bytes,
) -> u64 {
    guard(0, || {
        let Some(tracker) = tracker.as_mut() else {
            return 0;
        };
        tracker.prepare(
            Scope {
                generation,
                revision,
            },
            text.as_slice(),
            Vec::new(),
            std::iter::once((reading.as_slice(), value.as_slice())),
        )
    })
}

#[no_mangle]
unsafe extern "C" fn catj_tracker_prepare(
    tracker: *mut Tracker,
    generation: u64,
    revision: i32,
    text: Bytes,
    corrections: *const CorrectionView,
    correction_count: usize,
    segments: *const SegmentView,
    segment_count: usize,
) -> u64 {
    guard(0, || {
        let Some(tracker) = tracker.as_mut() else {
            return 0;
        };
        let choices = slice(corrections, correction_count);
        let choices = if let ([entry], 1) = (choices, tracker.spare_choice.len()) {
            let mut scratch = std::mem::take(&mut tracker.spare_choice);
            let dest = &mut scratch[0];
            dest.reading.extend_from_slice(entry.reading.as_slice());
            dest.rejected.extend_from_slice(entry.rejected.as_slice());
            dest.accepted.extend_from_slice(entry.accepted.as_slice());
            dest.preceding_reading
                .extend_from_slice(entry.preceding_reading.as_slice());
            dest.following_reading
                .extend_from_slice(entry.following_reading.as_slice());
            dest.original_head
                .extend_from_slice(entry.original_head.as_slice());
            scratch
        } else {
            choices.iter().map(|entry| entry.to_owned_data()).collect()
        };
        tracker.prepare(
            Scope {
                generation,
                revision,
            },
            text.as_slice(),
            choices,
            slice(segments, segment_count)
                .iter()
                .map(|part| (part.reading.as_slice(), part.value.as_slice())),
        )
    })
}

#[no_mangle]
unsafe extern "C" fn catj_tracker_confirm(
    tracker: *mut Tracker,
    id: u64,
    generation: u64,
    revision: i32,
    text: Bytes,
    starts_new_run: bool,
    replaced_id: u64,
    offset_utf16: u32,
) -> bool {
    guard(false, || {
        let Some(tracker) = tracker.as_mut() else {
            return false;
        };
        tracker.confirm(
            id,
            Scope {
                generation,
                revision,
            },
            text.as_slice(),
            starts_new_run,
            replaced_id,
            offset_utf16,
        )
    })
}

#[no_mangle]
unsafe extern "C" fn catj_tracker_take(
    tracker: *mut Tracker,
    skip_gaps: bool,
    output: *mut c_void,
    emit: extern "C" fn(*mut c_void, u64, Bytes, *const CorrectionView, usize, bool),
) -> bool {
    guard(false, || {
        let Some(tracker) = tracker.as_mut() else {
            return false;
        };
        let generation = tracker.scope.generation;
        tracker
            .take_ready(skip_gaps, |record| {
                let one;
                let many;
                let views: &[CorrectionView] = match record.corrections.as_slice() {
                    [] => &[],
                    [choice] => {
                        one = CorrectionView::from(choice);
                        std::slice::from_ref(&one)
                    }
                    choices => {
                        many = choices.iter().map(CorrectionView::from).collect::<Vec<_>>();
                        &many
                    }
                };
                emit(
                    output,
                    generation,
                    record.data.text().into(),
                    views.as_ptr(),
                    views.len(),
                    record.starts_new_run,
                );
                true
            })
            .unwrap_or(false)
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn inline_boundary_and_distinct_surfaces_keep_exact_bytes() {
        let mut tracker = Tracker::default();
        let scope = Scope::default();
        let value = b"a\0\xff".as_slice();
        for (reading_len, text, inline) in [
            (INLINE_BYTES - value.len(), value, true),
            (INLINE_BYTES - value.len() + 1, value, false),
            (2, b"other", false),
            (0, value, true),
        ] {
            let reading = vec![b'x'; reading_len];
            let id = tracker.prepare(
                scope,
                text,
                vec![],
                std::iter::once((reading.as_slice(), value)),
            );
            assert_eq!(
                matches!(tracker.pending[0].data, Payload::Single { .. }),
                inline
            );
            assert!(!tracker.confirm(id, scope, b"a", false, 0, 0));
            assert!(tracker.confirm(id, scope, text, false, 0, 0));
            tracker
                .take_ready(false, |r| assert_eq!(r.data.text(), text))
                .unwrap();
            let previous = tracker.previous.as_ref().unwrap().segments();
            assert_eq!(previous[0].reading, reading);
            assert_eq!(previous[0].value, value);
        }
    }

    #[test]
    fn reused_buffers_are_empty_and_do_not_alias_pending_or_previous_segments() {
        let scope = Scope::default();
        let mut tracker = Tracker::default();
        for text in [b"alpha".as_slice(), b"bravo", b"cat"] {
            let id = tracker.prepare(
                scope,
                text,
                vec![],
                std::iter::once((b"xyz".as_slice(), b"part".as_slice())),
            );
            assert!(tracker.confirm(id, scope, text, false, 0, 0));
            tracker
                .take_ready(false, |r| assert_eq!(r.data.text(), text))
                .unwrap();
            assert!(tracker.spare.text.is_empty());
            assert!(tracker.spare.text.capacity() >= text.len());
            assert_eq!(
                tracker.previous.as_ref().unwrap().segments()[0].value,
                b"part"
            );
        }
        let part = &tracker.spare.segments[0];
        assert!(part.reading.is_empty() && part.value.is_empty());
        let text = tracker.spare.text.as_ptr();
        let value = part.value.as_ptr();
        tracker.prepare(
            scope,
            b"B!",
            vec![],
            std::iter::once((b"x".as_slice(), b"B".as_slice())),
        );
        let Payload::General(pending) = &tracker.pending[0].data else {
            panic!()
        };
        assert_eq!(pending.text.as_ptr(), text);
        assert_eq!(pending.segments[0].value.as_ptr(), value);
        assert_eq!(pending.segments[0].value, b"B");
        assert_eq!(
            tracker.previous.as_ref().unwrap().segments()[0].value,
            b"part"
        );
        tracker.reset();
        assert!(tracker.previous.is_none());
        assert_eq!(tracker.spare.text.capacity(), 0);
    }

    #[test]
    fn only_an_already_drained_predecessor_can_supply_a_correction() {
        let mut tracker = Tracker::default();
        let scope = Scope {
            generation: 1,
            revision: 2,
        };
        let first = tracker.prepare(
            scope,
            b"A",
            vec![],
            std::iter::once((b"read".as_slice(), b"A".as_slice())),
        );
        let second = tracker.prepare(
            scope,
            b"B",
            vec![],
            std::iter::once((b"read".as_slice(), b"B".as_slice())),
        );
        assert!(tracker.confirm(first, scope, b"A", false, 0, 0));
        let mut early = tracker.clone();
        assert!(early.confirm(second, scope, b"B", false, first, 0));
        early.take_ready(false, |_| ()).unwrap();
        assert!(early
            .take_ready(false, |r| r.corrections.is_empty())
            .unwrap());

        tracker.take_ready(false, |_| ()).unwrap();
        assert!(tracker.confirm(second, scope, b"B", false, first, 0));
        let changes = tracker
            .take_ready(false, |r| r.corrections.clone())
            .unwrap();
        assert_eq!(changes.len(), 1);
        assert_eq!(changes[0].rejected, b"A");
        assert_eq!(changes[0].accepted, b"B");
    }

    #[test]
    fn revision_change_drops_pending_and_prevents_stale_acknowledgements() {
        let mut tracker = Tracker::default();
        let old = Scope {
            generation: 9,
            revision: -1,
        };
        let new = Scope { revision: 0, ..old };
        let first = tracker.prepare(old, b"a\0b", vec![], std::iter::empty());
        let second = tracker.prepare(new, b"a\0b", vec![], std::iter::empty());
        assert!(!tracker.confirm(first, old, b"a\0b", false, 0, 0));
        assert!(!tracker.confirm(second, new, b"a", false, 0, 0));
        assert!(tracker.confirm(second, new, b"a\0b", false, first, 0));
        tracker
            .take_ready(false, |r| assert_eq!(r.data.text(), b"a\0b"))
            .unwrap();
    }
}
