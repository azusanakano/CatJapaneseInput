//! In-memory composition measurements shared by both Mozc clients.
//! Only a numeric sample travels with the pending commit. The server must
//! still confirm the insertion and its epoch before persisting the sample.
use crate::{guard, Bytes};

#[repr(C)]
#[derive(Default)]
pub(crate) struct Sample {
    pub epoch: u64,
    pub keys: u32,
    pub characters: u32,
    pub converted: bool,
    pub initial: bool,
    pub offered: bool,
    pub top1: bool,
    pub top3: bool,
    pub word: bool,
    pub pair: bool,
}

#[derive(Default)]
struct Offer {
    epoch: u64,
    value: Vec<u8>,
    pair: bool,
}

#[derive(Default)]
struct Composition {
    keys: u32,
    initial: Vec<u8>,
    suggestions: [Vec<u8>; 3],
    word: Offer,
}

impl Composition {
    fn measure(&self, epoch: u64, result: &[u8]) -> Sample {
        // Mozc uses valid UTF-8. Count scalars, including supplementary
        // characters, and compare only with candidates actually offered.
        let offered = !self.suggestions[0].is_empty();
        let top3 = offered && self.suggestions.iter().any(|candidate| candidate == result);
        let word = top3 && self.word.value == result;
        Sample {
            epoch,
            keys: self.keys,
            characters: result.iter().filter(|byte| **byte & 0xc0 != 0x80).count() as u32,
            converted: !self.initial.is_empty(),
            initial: self.initial == result,
            offered,
            top1: self.suggestions[0] == result,
            top3,
            word,
            pair: word && self.word.pair,
        }
    }
}

#[derive(Default)]
struct Tracker {
    epoch: u64,
    revision: i32,
    composition: Composition,
    pending: Offer,
}

#[derive(Default)]
struct Event<'a> {
    epoch: u64,
    revision: i32,
    key: bool,
    composing: bool,
    selecting: bool,
    suggestions: [&'a [u8]; 3],
    conversion: &'a [u8],
    result: &'a [u8],
}

impl Tracker {
    fn reset(&mut self) {
        if self.epoch != 0 || self.pending.epoch != 0 {
            *self = Self::default();
        }
    }

    fn observe(&mut self, event: Event<'_>) -> Sample {
        if event.epoch == 0 {
            self.reset();
            return Sample::default();
        }
        let composition = &mut self.composition;
        if self.epoch != event.epoch || self.revision != event.revision {
            *composition = Composition::default();
            self.epoch = event.epoch;
            self.revision = event.revision;
        }
        // A key that commits and starts another reading belongs to that
        // reading. Mouse submission leaves the key count unchanged.
        let starts_next = event.key && event.composing && !event.result.is_empty();
        if event.key && !starts_next {
            composition.keys = composition.keys.saturating_add(1);
        }
        let mut sample = Sample::default();
        if !event.result.is_empty() {
            sample = composition.measure(self.epoch, event.result);
            *composition = Composition {
                keys: starts_next.into(),
                ..Composition::default()
            };
        }
        let pending = std::mem::take(&mut self.pending);
        if event.composing {
            // Returning to the reading cancels the initial choice only.
            composition.initial.clear();
            for (target, candidate) in composition.suggestions.iter_mut().zip(event.suggestions) {
                target.clear();
                target.extend_from_slice(candidate);
            }
            composition.word = if pending.epoch == event.epoch {
                pending
            } else {
                Offer::default()
            };
        } else if !event.conversion.is_empty() {
            if composition.initial.is_empty() {
                composition.initial.extend_from_slice(event.conversion);
            }
        } else if !event.selecting && event.result.is_empty() {
            *composition = Composition::default();
        }
        sample
    }
}

#[repr(C)]
struct EventView {
    epoch: u64,
    revision: i32,
    key: bool,
    composing: bool,
    selecting: bool,
    suggestions: [Bytes; 3],
    conversion: Bytes,
    result: Bytes,
}

#[no_mangle]
extern "C" fn catj_measure_new() -> *mut Tracker {
    guard(std::ptr::null_mut(), || Box::into_raw(Box::default()))
}

#[no_mangle]
unsafe extern "C" fn catj_measure_drop(tracker: *mut Tracker) {
    if !tracker.is_null() {
        drop(unsafe { Box::from_raw(tracker) });
    }
}

#[no_mangle]
extern "C" fn catj_measure_reset(tracker: &mut Tracker) {
    tracker.reset();
}

#[no_mangle]
unsafe extern "C" fn catj_measure_offer(
    tracker: &mut Tracker,
    epoch: u64,
    value: Bytes,
    pair: bool,
) {
    if epoch != 0 {
        tracker.pending = guard(Offer::default(), || Offer {
            epoch,
            value: unsafe { value.as_slice() }.to_vec(),
            pair,
        });
    }
}

#[no_mangle]
unsafe extern "C" fn catj_measure_observe(
    tracker: &mut Tracker,
    view: &EventView,
    out: &mut Sample,
) {
    *out = guard(Sample::default(), || {
        // Mozc owns all byte ranges until this call returns.
        tracker.observe(Event {
            epoch: view.epoch,
            revision: view.revision,
            key: view.key,
            composing: view.composing,
            selecting: view.selecting,
            suggestions: std::array::from_fn(|i| unsafe { view.suggestions[i].as_slice() }),
            conversion: unsafe { view.conversion.as_slice() },
            result: unsafe { view.result.as_slice() },
        })
    });
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn next_reading_keeps_its_first_key_and_only_its_suggestions() {
        let mut tracker = Tracker::default();
        tracker.observe(Event {
            epoch: 5,
            key: true,
            conversion: b"a",
            ..Event::default()
        });
        let first = tracker.observe(Event {
            epoch: 5,
            key: true,
            composing: true,
            suggestions: [b"b", b"", b""],
            result: b"a",
            ..Event::default()
        });
        assert!(first.initial && first.keys == 1 && !first.offered);
        let second = tracker.observe(Event {
            epoch: 5,
            key: true,
            result: b"b",
            ..Event::default()
        });
        assert!(second.top1 && second.keys == 2 && !second.converted);
    }

    #[test]
    fn revision_and_opt_out_discard_candidates_and_effort() {
        let mut tracker = Tracker::default();
        tracker.observe(Event {
            epoch: 1,
            key: true,
            composing: true,
            suggestions: [b"a", b"", b""],
            ..Event::default()
        });
        let sample = tracker.observe(Event {
            epoch: 1,
            revision: 2,
            result: "猫🐈".as_bytes(),
            ..Event::default()
        });
        assert_eq!(
            (sample.keys, sample.characters, sample.offered),
            (0, 2, false)
        );
        tracker.observe(Event {
            epoch: 1,
            key: true,
            conversion: b"a",
            ..Event::default()
        });
        let disabled = tracker.observe(Event {
            result: b"a",
            ..Event::default()
        });
        assert_eq!(disabled.epoch, 0);
        assert_eq!(tracker.epoch, 0);
    }
}
