//! CATJEFF1 is shared by the settings dialog and the Mozc server. The
//! Windows and Linux implementations only differ in opening and locking
//! the mapping. All other operations share a single on-disk layout.
use crate::{efficiency::Sample, guard};
use std::sync::atomic::{AtomicU64, Ordering::SeqCst};

#[cfg(windows)]
#[path = "windows/efficiency.rs"]
mod platform;
#[cfg(target_os = "linux")]
#[path = "linux/efficiency.rs"]
mod platform;
use platform::Log;

const FORMAT: u64 = u64::from_le_bytes(*b"CATJEFF1");
const DAYS: usize = 30;
const COUNTERS: usize = 10;

#[repr(C)]
#[derive(Default, Debug, Copy, Clone, PartialEq, Eq)]
struct Day {
    date: u64,
    counts: [u64; COUNTERS],
}

impl Day {
    fn add(&mut self, other: &Self) {
        for (count, delta) in self.counts.iter_mut().zip(other.counts) {
            *count = count.saturating_add(delta);
        }
    }
}

impl Sample {
    fn day(&self, date: u32) -> Day {
        Day {
            date: date.into(),
            counts: [
                1,
                self.characters.into(),
                self.keys.into(),
                self.converted.into(),
                self.initial.into(),
                self.offered.into(),
                self.top1.into(),
                self.top3.into(),
                self.word.into(),
                self.pair.into(),
            ],
        }
    }
}

#[repr(C)]
struct Row {
    date: AtomicU64,
    counts: [AtomicU64; COUNTERS],
}

impl Row {
    fn read(&self) -> Day {
        Day {
            date: self.date.load(SeqCst),
            counts: std::array::from_fn(|i| self.counts[i].load(SeqCst)),
        }
    }

    fn write(&self, day: &Day) {
        self.date.store(day.date, SeqCst);
        for (count, value) in self.counts.iter().zip(day.counts) {
            count.store(value, SeqCst);
        }
    }
}

#[repr(C)]
struct Layout {
    format: AtomicU64,
    epoch: AtomicU64,
    days: [Row; DAYS],
}

const SIZE: usize = size_of::<Layout>();
const _: () = assert!(SIZE == 16 + 30 * 88 && size_of::<Day>() == 88 && size_of::<Sample>() == 24);

impl Layout {
    fn record(&self, epoch: u64, sample: Day) {
        if epoch & 1 == 0 || self.epoch.load(SeqCst) != epoch {
            return;
        }
        let row = self
            .days
            .iter()
            .find(|row| row.date.load(SeqCst) == sample.date)
            .or_else(|| self.days.iter().min_by_key(|row| row.date.load(SeqCst)))
            .unwrap();
        let mut day = row.read();
        if day.date > sample.date {
            return;
        }
        if day.date != sample.date {
            day = Day {
                date: sample.date,
                ..Day::default()
            };
        }
        day.add(&sample);
        row.write(&day);
    }
}

impl Log {
    fn epoch(&self) -> u64 {
        if self.current().is_none() {
            self.locked(false, true, |_| {});
        }
        let epoch = self.current().map_or(0, |data| data.epoch.load(SeqCst));
        if epoch & 1 == 1 {
            epoch
        } else {
            0
        }
    }

    fn enable(&self, enabled: bool) -> bool {
        self.locked(enabled, false, |data| {
            if data.epoch.load(SeqCst) & 1 != u64::from(enabled) {
                data.epoch.fetch_add(1, SeqCst);
            }
        })
    }

    fn reset(&self) -> bool {
        self.locked(false, false, |data| {
            for row in &data.days {
                row.write(&Day::default());
            }
            data.epoch.fetch_add(2, SeqCst);
        })
    }

    fn record(&self, sample: &Sample, date: u32) {
        if date != 0 && sample.characters != 0 && sample.epoch != 0 && sample.epoch == self.epoch()
        {
            self.locked(false, false, |data| {
                data.record(sample.epoch, sample.day(date))
            });
        }
    }

    fn read(&self, days: &mut [Day; DAYS], enabled: &mut bool) -> bool {
        *days = [Day::default(); DAYS];
        *enabled = false;
        let ok = self.locked(false, false, |data| {
            *days = std::array::from_fn(|i| data.days[i].read());
            *enabled = data.epoch.load(SeqCst) & 1 == 1;
        });
        days.sort_unstable_by_key(|day| std::cmp::Reverse(day.date));
        ok
    }
}

// C++ owns the opaque handle, and keeps it alive for all concurrent calls.
#[no_mangle]
unsafe extern "C" fn catj_log_drop(log: *mut Log) {
    if !log.is_null() {
        drop(unsafe { Box::from_raw(log) });
    }
}

#[no_mangle]
extern "C" fn catj_log_epoch(log: &Log) -> u64 {
    guard(0, || log.epoch())
}

#[no_mangle]
extern "C" fn catj_log_enable(log: &Log, enabled: bool) -> bool {
    guard(false, || log.enable(enabled))
}

#[no_mangle]
extern "C" fn catj_log_reset(log: &Log) -> bool {
    guard(false, || log.reset())
}

#[no_mangle]
extern "C" fn catj_log_record(log: &Log, sample: &Sample, date: u32) {
    guard((), || log.record(sample, date));
}

#[no_mangle]
extern "C" fn catj_log_read(log: &Log, days: &mut [Day; DAYS], enabled: &mut bool) -> bool {
    guard(false, || log.read(days, enabled))
}

#[no_mangle]
extern "C" fn catj_log_add(day: &mut Day, delta: Day) {
    day.add(&delta);
}
