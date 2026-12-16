//! Fixed-size queue for asynchronous TSF confirmations. The session owns
//! the strings and vectors in eight slots. Release by slot number, without
//! retaining a pointer into a C++ string or a moved session.

use crate::{guard, Bytes};

// The slot number is the low three bits of the issue ID. Entries are issued
// consecutively, and only a prefix is ever removed. Bit zero of each mask
// refers to the oldest pending ID, independent of physical slot wraparound.
const CAPACITY: u8 = u8::BITS as u8;

// Keep this plain layout in sync with rust::Tracker in catj_commit_tracker.cc.
// A zero-initialized tracker is empty. No pointer or destructor is required.
#[repr(C)]
#[derive(Clone, Copy, Default)]
struct Tracker {
    generation: u64,
    last_id: u64,
    previous_id: u64,
    revision: i32,
    len: u8,
    confirmed: u8,
    starts_new: u8,
}

#[repr(u8)]
#[derive(Debug, PartialEq, Eq)]
enum Ack {
    Rejected,
    Confirmed,
    CheckRetype,
}

#[repr(C)]
#[derive(Debug, Default, PartialEq, Eq)]
struct Delivery {
    slot: u8,
    skipped: u8,
    starts_new_run: bool,
    available: bool,
}

const _: () = assert!(std::mem::size_of::<Tracker>() == 32);
const _: () = assert!(std::mem::size_of::<Delivery>() == 4);

impl Tracker {
    fn reset(&mut self) {
        // A late notification from before a reset must not match a new ID.
        self.previous_id = 0;
        self.len = 0;
        self.confirmed = 0;
        self.starts_new = 0;
    }

    fn prepare(&mut self, generation: u64, revision: i32) -> (u64, bool) {
        let changed = self.generation != generation || self.revision != revision;
        if changed {
            self.reset();
            self.generation = generation;
            self.revision = revision;
        }
        if self.len == CAPACITY {
            // Reuse the oldest slot and break the run at the next entry.
            self.confirmed >>= 1;
            self.starts_new = (self.starts_new >> 1) | 1;
        } else {
            self.len += 1;
        }
        self.last_id = self.last_id.wrapping_add(1);
        (self.last_id, changed)
    }

    fn confirm(
        &mut self,
        id: u64,
        generation: u64,
        revision: i32,
        matched: bool,
        starts_new_run: bool,
        replaced_id: u64,
    ) -> Ack {
        let age = self.last_id.wrapping_sub(id);
        if age >= u64::from(self.len)
            || self.generation != generation
            || self.revision != revision
            || !matched
        {
            return Ack::Rejected;
        }
        let bit = 1 << (self.len - 1 - age as u8);
        if self.confirmed & bit != 0 {
            return Ack::Rejected;
        }
        self.confirmed |= bit;
        if starts_new_run {
            self.starts_new |= bit;
        }
        // Check the predecessor at ACK time. Draining late notifications
        // in order must never invent a replacement relationship.
        if replaced_id != 0 && self.previous_id == replaced_id && id == replaced_id.wrapping_add(1)
        {
            Ack::CheckRetype
        } else {
            Ack::Confirmed
        }
    }

    fn take(&mut self, skip_gaps: bool) -> Delivery {
        if self.confirmed == 0 || (!skip_gaps && self.confirmed & 1 == 0) {
            return Delivery::default();
        }
        let skipped = self.confirmed.trailing_zeros() as u8;
        let count = skipped + 1;
        let starts_new_run = skipped != 0 || self.starts_new & 1 != 0;
        // Widen first so taking all eight entries is a valid shift.
        self.confirmed = (u16::from(self.confirmed) >> count) as u8;
        self.starts_new = (u16::from(self.starts_new) >> count) as u8;
        self.len -= count;
        self.previous_id = self.last_id.wrapping_sub(u64::from(self.len));
        Delivery {
            slot: self.previous_id as u8 & (CAPACITY - 1),
            skipped,
            starts_new_run,
            available: true,
        }
    }
}

// The caller supplies one exclusive session state and valid input spans
// for the duration of the call. No borrowed data survives the call.
#[no_mangle]
extern "C" fn catj_tracker_prepare(
    tracker: &mut Tracker,
    generation: u64,
    revision: i32,
    reset: &mut bool,
) -> u64 {
    let (id, changed) = tracker.prepare(generation, revision);
    *reset = changed;
    id
}

#[no_mangle]
unsafe extern "C" fn catj_tracker_confirm(
    tracker: &mut Tracker,
    id: u64,
    generation: u64,
    revision: i32,
    expected: Bytes,
    supplied: Bytes,
    starts_new_run: bool,
    replaced_id: u64,
) -> Ack {
    guard(Ack::Rejected, || {
        tracker.confirm(
            id,
            generation,
            revision,
            expected.as_slice() == supplied.as_slice(),
            starts_new_run,
            replaced_id,
        )
    })
}

#[no_mangle]
extern "C" fn catj_tracker_take(tracker: &mut Tracker, skip_gaps: bool) -> Delivery {
    tracker.take(skip_gaps)
}

#[no_mangle]
extern "C" fn catj_tracker_reset(tracker: &mut Tracker) {
    tracker.reset();
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn every_ack_pattern_drains_in_order_across_slot_wraparound() {
        for mask in 0..=u8::MAX {
            let mut q = Tracker {
                last_id: 6,
                ..Tracker::default()
            };
            for _ in 0..8 {
                q.prepare(1, 2);
            }
            for i in (0..8).rev() {
                if mask & (1 << i) != 0 {
                    let id = 7 + i;
                    assert_eq!(q.confirm(id, 1, 2, true, i == 2, 0), Ack::Confirmed);
                    assert_eq!(q.confirm(id, 1, 2, true, false, 0), Ack::Rejected);
                }
            }
            let mut head = 0;
            for i in 0..8 {
                if mask & (1 << i) == 0 {
                    continue;
                }
                if i > head {
                    assert!(!q.take(false).available);
                }
                let delivery = q.take(true);
                assert_eq!(
                    delivery,
                    Delivery {
                        slot: (7 + i) % CAPACITY,
                        skipped: i - head,
                        starts_new_run: i == 2 || i > head,
                        available: true,
                    }
                );
                head = i + 1;
            }
            assert!(!q.take(true).available);
            assert_eq!(q.len, CAPACITY - head);
        }
    }

    #[test]
    fn stale_ids_cannot_confirm_reused_slots_with_identical_text() {
        let mut q = Tracker::default();
        for _ in 0..32 {
            let (id, _) = q.prepare(2, 3);
            for other in [id.wrapping_sub(8), id + 8] {
                assert_eq!(q.confirm(other, 2, 3, true, true, 0), Ack::Rejected);
            }
            assert_eq!(q.confirm(id, 2, 3, true, false, 0), Ack::Confirmed);
            let taken = q.take(false);
            assert_eq!(u64::from(taken.slot), id % 8);
            assert!(!taken.starts_new_run);
        }
    }

    #[test]
    fn an_overflow_drops_only_the_oldest_and_marks_the_next() {
        let mut q = Tracker::default();
        for _ in 0..8 {
            q.prepare(1, 42);
        }
        assert_eq!(q.confirm(2, 1, 42, true, false, 0), Ack::Confirmed);
        assert_eq!(q.prepare(1, 42), (9, false));
        assert_eq!(q.confirm(1, 1, 42, true, false, 0), Ack::Rejected);
        assert!(q.take(false).starts_new_run);
        assert_eq!(q.confirm(9, 1, 42, true, false, 0), Ack::Confirmed);
        assert_eq!(q.take(true).skipped, 6);
        assert_eq!(q.len, 0);
    }

    #[test]
    fn only_a_drained_predecessor_can_supply_a_correction() {
        let mut q = Tracker::default();
        q.prepare(1, 42);
        q.prepare(1, 42);
        assert_eq!(q.confirm(1, 1, 42, true, false, 0), Ack::Confirmed);
        let mut early = q;
        assert_eq!(early.confirm(2, 1, 42, true, false, 1), Ack::Confirmed);
        assert!(q.take(false).available);
        assert_eq!(q.confirm(2, 1, 42, true, false, 1), Ack::CheckRetype);
    }

    #[test]
    fn invalid_notifications_never_consume_a_slot() {
        let mut q = Tracker::default();
        let (id, _) = q.prepare(4, 3);
        for (generation, revision, matches) in [(5, 3, true), (4, 2, true), (4, 3, false)] {
            assert_eq!(
                q.confirm(id, generation, revision, matches, true, 0),
                Ack::Rejected
            );
        }
        assert!(!q.take(true).available);
        assert_eq!(q.confirm(id, 4, 3, true, false, 0), Ack::Confirmed);
        assert!(!q.take(false).starts_new_run);
    }

    #[test]
    fn changes_of_scope_or_explicit_resets_discard_stale_ids() {
        let mut q = Tracker::default();
        q.prepare(1, 2);
        assert_eq!(q.prepare(2, 2), (2, true));
        assert_eq!(q.confirm(1, 2, 2, true, false, 0), Ack::Rejected);
        assert_eq!(q.prepare(2, 3), (3, true));
        assert_eq!(q.confirm(2, 2, 3, true, false, 0), Ack::Rejected);
        q.reset();
        assert_eq!(q.confirm(3, 2, 3, true, false, 0), Ack::Rejected);
        assert_eq!(q.prepare(2, 3), (4, false));
    }
}
