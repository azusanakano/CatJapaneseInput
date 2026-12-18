//! One profile per IME server. The worker exclusively owns the Win32
//! callbacks. All file access, XPRESS and DPAPI calls run outside the lock.
//! Snapshot readers get immutable copies only when their revision changes.

use crate::{correction, guard, words, Bytes, Correction, CorrectionView, SegmentView};
use std::collections::BTreeSet;
use std::ffi::c_void;
use std::sync::{Arc, Condvar, Mutex, MutexGuard};
use std::thread::{self, JoinHandle};
use std::time::Duration;

const MAX_TEXT: usize = 32 * 1024;
// Some V1 and V2 files retained 8,193 four-byte scalars.
const READABLE: usize = 8193 * 4;
const MAX_PAYLOAD: usize = 4 + READABLE + correction::MAX_SERIALIZED;
const MAX_FILE: usize = MAX_PAYLOAD + 16 * 1024;
const V1: &[u8; 17] = b"CatjInputHistory1";
const V2: &[u8; 17] = b"CatjInputHistory2";
const WORDS: &[u8; 17] = b"CatjWordHistory01";
const MAX_WORD_FILE: usize = words::MAX_BYTES + words::MAX_BYTES / 8 + 16 * 1024;
const WRITE_DELAY: Duration = Duration::from_millis(250);
const MAX_DELAY: Duration = Duration::from_secs(30);

#[derive(Default)]
struct Contents {
    text: String,
    corrections: Arc<Vec<Correction>>,
    words: words::Memory,
}

impl Contents {
    // Never retain a partial leading scalar or more than the last 32 KiB.
    // Do not copy a potentially very large confirmation just to truncate it.
    fn append(&mut self, text: &str, new_run: bool) -> bool {
        let had_text = !self.text.is_empty();
        if text.len() >= MAX_TEXT {
            let at = text.ceil_char_boundary(text.len() - MAX_TEXT);
            self.text.clear();
            self.text.push_str(&text[at..]);
            return had_text || at != 0;
        }
        let separator = had_text && !text.is_empty() && new_run;
        let discard =
            (self.text.len() + usize::from(separator) + text.len()).saturating_sub(MAX_TEXT);
        if discard != 0 {
            self.text.drain(..self.text.ceil_char_boundary(discard));
        }
        if separator {
            self.text.push('\n');
        }
        self.text.push_str(text);
        discard != 0
    }

    fn record(&mut self, entry: Correction) {
        let entries = Arc::make_mut(&mut self.corrections);
        let index = correction::evict_index(entries.iter().map(Correction::from), &entry);
        if index < entries.len() {
            entries.remove(index);
        }
        entries.push(entry);
    }

    fn decode(payload: &[u8], legacy: bool) -> Result<Self, Status> {
        let (text, corrections) = if legacy {
            (payload, Vec::new())
        } else {
            let (size, body) = payload.split_first_chunk::<4>().ok_or(Status::Corrupt)?;
            let n = u32::from_le_bytes(*size) as usize;
            if n > READABLE || n > body.len() {
                return Err(Status::Corrupt);
            }
            let entries = correction::deserialize(&body[n..]).ok_or(Status::Unsupported)?;
            (&body[..n], entries)
        };
        if text.len() > READABLE {
            return Err(Status::Unsupported);
        }
        Ok(Self {
            text: std::str::from_utf8(text)
                .map_err(|_| Status::Corrupt)?
                .to_owned(),
            corrections: Arc::new(corrections),
            words: words::Memory::default(),
        })
    }

    fn encode(&self) -> Vec<u8> {
        // V2 has a little-endian byte count and the same CATJC1 suffix as
        // the synchronous CorrectionHistory adapter.
        let entries = correction::serialize(self.corrections.iter().map(Correction::from));
        let mut payload = Vec::with_capacity(4 + self.text.len() + entries.len());
        payload.extend_from_slice(&(self.text.len() as u32).to_le_bytes());
        payload.extend_from_slice(self.text.as_bytes());
        payload.extend_from_slice(&entries);
        payload
    }
}

// Mirror CatjHistoryStorage::Callbacks in history_storage.h. The C++ owner
// keeps its immutable paths alive through catj_history_drop (which joins).
#[repr(u8)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[allow(dead_code)] // Missing, Cleared and Retry are produced by Win32 only.
enum Status {
    Loaded,
    Missing,
    Cleared,
    Corrupt,
    Retry,
    Unsupported,
}

#[repr(u8)]
enum Warning {
    Restore,
    Unsupported,
    Write,
    Worker,
}

#[repr(C)]
struct Storage {
    context: *const c_void,
    read: extern "C" fn(*const c_void, *mut u8, usize, &mut usize) -> Status,
    decompress: extern "C" fn(Bytes, *mut u8, usize, &mut usize) -> Status,
    write: extern "C" fn(*const c_void, Bytes, Bytes, usize) -> bool,
    clear: extern "C" fn(*const c_void) -> bool,
    warn: extern "C" fn(Warning),
}

// SAFETY: The only user of the callback table is its single worker. The
// context is a stable, immutable C++ object, destroyed only after joining.
unsafe impl Send for Storage {}

impl Storage {
    // Grow once using the encrypted file size or XPRESS's output size.
    // A missing or small word file shouldn't reserve space for 100,000 words.
    fn load_buffer(
        limit: usize,
        mut fill: impl FnMut(*mut u8, usize, &mut usize) -> Status,
    ) -> Result<Vec<u8>, Status> {
        let mut data = vec![0; limit.min(64 * 1024)];
        let mut n = 0;
        let mut status = fill(data.as_mut_ptr(), data.len(), &mut n);
        if status == Status::Unsupported && n > data.len() && n <= limit {
            data.resize(n, 0);
            n = 0;
            status = fill(data.as_mut_ptr(), data.len(), &mut n);
        }
        if status != Status::Loaded {
            return Err(status);
        }
        if n > data.len() {
            return Err(Status::Corrupt);
        }
        data.truncate(n);
        Ok(data)
    }

    fn restore(&self, word_file: bool) -> Result<Contents, Status> {
        let limit = if word_file { MAX_WORD_FILE } else { MAX_FILE };
        let data = Self::load_buffer(limit, |out, len, n| (self.read)(self.context, out, len, n))?;
        if data.len() <= V1.len() {
            return Err(Status::Corrupt);
        }
        let (format, compressed) = data.split_at(V1.len());
        let capacity = if word_file {
            if format != WORDS {
                return Err(Status::Unsupported);
            }
            words::MAX_BYTES
        } else if format == V1 {
            READABLE
        } else if format == V2 {
            MAX_PAYLOAD
        } else {
            return Err(Status::Unsupported);
        };
        let payload = Self::load_buffer(capacity, |out, len, n| {
            (self.decompress)(compressed.into(), out, len, n)
        })?;
        let bytes = payload.as_slice();
        if word_file {
            return Ok(Contents {
                words: words::Memory::decode(bytes).ok_or(Status::Corrupt)?,
                ..Contents::default()
            });
        }
        Contents::decode(bytes, format == V1)
    }

    fn save(&self, contents: &Contents, word_file: bool) -> bool {
        if word_file {
            let bytes = contents.words.encode();
            let capacity = bytes.len() + bytes.len() / 8 + 16 * 1024;
            return (self.write)(
                self.context,
                WORDS.as_slice().into(),
                bytes.as_slice().into(),
                capacity,
            );
        }
        let encoded;
        let (tag, payload) = if contents.corrections.is_empty() {
            (V1, contents.text.as_bytes())
        } else {
            encoded = contents.encode();
            (V2, encoded.as_slice())
        };
        (self.write)(
            self.context,
            tag.as_slice().into(),
            payload.into(),
            MAX_FILE,
        )
    }
}

#[derive(Default)]
struct State {
    contents: Contents,
    // Only the word worker has a pending restore. Deletes made while it
    // reads or retries must also apply to the older copy on disk.
    pending_word_deletions: Option<BTreeSet<(Box<str>, Box<str>)>>,
    revision: u64,
    clear_revision: u64,
    completed_clear: u64,
    text_revision: u64,
    corrections_revision: u64,
    clear_succeeded: bool,
    first_new_run: bool,
    truncated: bool,
    stopping: bool,
    exited: bool,
}

impl State {
    fn merge(&mut self, mut restored: Contents) {
        if let Some(deleted) = self.pending_word_deletions.take() {
            for (reading, value) in deleted {
                restored.words.remove(&reading, &value);
            }
        }
        if !restored.words.is_empty() {
            restored
                .words
                .merge(std::mem::take(&mut self.contents.words));
            self.contents.words = std::mem::take(&mut restored.words);
        }
        // If startup appends already pushed out a prefix, the disk text
        // predates the entire retained window, even after UTF-8 alignment.
        if !self.truncated {
            restored.append(&self.contents.text, self.first_new_run);
            self.contents.text = std::mem::take(&mut restored.text);
            self.text_revision += 1;
        }
        if !restored.corrections.is_empty() {
            for entry in Arc::make_mut(&mut self.contents.corrections).drain(..) {
                restored.record(entry);
            }
            self.contents.corrections = restored.corrections;
            self.corrections_revision += 1;
        }
    }

    fn forget_word(&mut self, key: &str, value: &str) -> bool {
        // A locked file may delay restoration indefinitely. Never discard
        // an earlier deletion to acknowledge a new one.
        if self.exited
            || self
                .pending_word_deletions
                .as_ref()
                .is_some_and(|d| d.len() == words::LIMIT)
            || !self.contents.words.remove(key, value)
        {
            return false;
        }
        if let Some(deleted) = &mut self.pending_word_deletions {
            deleted.insert((key.into(), value.into()));
        }
        self.revision += 1;
        true
    }

    fn append(&mut self, text: &str, new_run: bool, generation: Option<u64>) -> bool {
        if self.exited || text.is_empty() || generation.is_some_and(|g| g != self.clear_revision) {
            return false;
        }
        if self.contents.text.is_empty() {
            self.first_new_run = new_run;
        }
        self.truncated |= self.contents.append(text, new_run);
        self.text_revision += 1;
        self.revision += 1;
        true
    }

    fn clear(&mut self) -> u64 {
        self.contents = Contents::default();
        self.pending_word_deletions = None;
        self.text_revision += 1;
        self.corrections_revision += 1;
        self.revision += 1;
        self.clear_revision = self.revision;
        self.clear_revision
    }
}

#[derive(Default)]
struct Shared {
    state: Mutex<State>,
    wake: Condvar,
}

impl Shared {
    fn lock(&self) -> MutexGuard<'_, State> {
        self.state.lock().unwrap_or_else(|p| p.into_inner())
    }

    fn run(&self, storage: &Storage, word_file: bool) {
        let mut state = self.lock();
        let mut delay = WRITE_DELAY;
        let waiting = |s: &mut State| !s.stopping && s.clear_revision == 0;
        while state.clear_revision == 0 {
            let last = state.stopping;
            drop(state);
            let restored = storage.restore(word_file);
            state = self.lock();
            if state.clear_revision != 0 {
                break;
            }
            match restored {
                Ok(contents) => state.merge(contents),
                Err(Status::Retry) => {
                    // Never overwrite a file that could not be read. On
                    // shutdown, attempt one final read without a delay.
                    if last {
                        (storage.warn)(Warning::Restore);
                        return;
                    }
                    state = self
                        .wake
                        .wait_timeout_while(state, delay, waiting)
                        .unwrap()
                        .0;
                    delay = (delay * 2).min(MAX_DELAY);
                    continue;
                }
                Err(Status::Unsupported) => {
                    state.pending_word_deletions = None;
                    (storage.warn)(Warning::Unsupported);
                    state = self.wake.wait_while(state, waiting).unwrap();
                    if state.clear_revision == 0 {
                        return;
                    }
                }
                _ => state.pending_word_deletions = None,
            }
            break;
        }

        let mut persisted = 0;
        // Batch larger snapshots. Shutdown and explicit clears skip the wait.
        let interval = if word_file {
            Duration::from_secs(2)
        } else {
            WRITE_DELAY
        };
        delay = interval;
        loop {
            state = self
                .wake
                .wait_while(state, |s| !s.stopping && s.revision == persisted)
                .unwrap();
            if state.revision == persisted {
                return;
            }
            state = self
                .wake
                .wait_timeout_while(state, delay, |s| {
                    !s.stopping && s.clear_revision == s.completed_clear
                })
                .unwrap()
                .0;

            let last = state.stopping;
            let target = state.revision;
            let clear_target = state.clear_revision;
            let snapshot = Contents {
                text: state.contents.text.clone(),
                corrections: Arc::clone(&state.contents.corrections),
                words: state.contents.words.clone(),
            };
            drop(state);
            let deleted = clear_target > persisted && (storage.clear)(storage.context);
            let saved = if snapshot.text.is_empty()
                && snapshot.corrections.is_empty()
                && (!word_file || (snapshot.words.is_empty() && clear_target == target))
            {
                deleted
            } else {
                storage.save(&snapshot, word_file)
            };
            drop(snapshot);
            if !saved && (delay == interval || last) {
                (storage.warn)(Warning::Write);
            }

            state = self.lock();
            if clear_target > state.completed_clear {
                state.completed_clear = clear_target;
                // A post-clear save can be staged while the marker is locked.
                // Only the deletion callback can acknowledge the clear.
                state.clear_succeeded = deleted;
                self.wake.notify_all();
            }
            if last {
                return;
            }
            if saved {
                persisted = target;
                delay = interval;
            } else {
                // Deletion and saving later input can succeed independently.
                if deleted {
                    persisted = clear_target;
                }
                delay = (delay * 2).min(MAX_DELAY);
            }
        }
    }
}

struct Profile {
    shared: Arc<Shared>,
    clear_gate: Mutex<()>,
    worker: JoinHandle<()>,
}

// The owner never destroys the handle concurrently with a call. Borrowed
// inputs are valid for one call only. Outputs are copied during the callback.
#[no_mangle]
extern "C" fn catj_history_new(storage: Storage, word_file: bool) -> *mut Profile {
    guard(std::ptr::null_mut(), || {
        let shared = Arc::new(Shared::default());
        if word_file {
            shared.lock().pending_word_deletions = Some(BTreeSet::new());
        }
        let worker_state = Arc::clone(&shared);
        let warn = storage.warn;
        let worker = thread::Builder::new().spawn(move || {
            let finished = guard(false, || {
                worker_state.run(&storage, word_file);
                true
            });
            // A failed worker must not strand callers waiting for Clear.
            worker_state.lock().exited = true;
            worker_state.wake.notify_all();
            if !finished {
                warn(Warning::Worker);
            }
        });
        match worker {
            Ok(worker) => Box::into_raw(Box::new(Profile {
                shared,
                clear_gate: Mutex::new(()),
                worker,
            })),
            Err(_) => {
                warn(Warning::Worker);
                std::ptr::null_mut()
            }
        }
    })
}

#[no_mangle]
unsafe extern "C" fn catj_history_drop(profile: *mut Profile) {
    if !profile.is_null() {
        let profile = unsafe { Box::from_raw(profile) };
        profile.shared.lock().stopping = true;
        profile.shared.wake.notify_all();
        let _ = profile.worker.join();
    }
}

#[no_mangle]
extern "C" fn catj_history_generation(profile: &Profile) -> u64 {
    profile.shared.lock().clear_revision
}

#[no_mangle]
unsafe extern "C" fn catj_history_append(
    profile: &Profile,
    text: Bytes,
    new_run: bool,
    check: bool,
    generation: u64,
) -> bool {
    guard(false, || {
        let Ok(text) = std::str::from_utf8(unsafe { text.as_slice() }) else {
            return false;
        };
        let changed = profile
            .shared
            .lock()
            .append(text, new_run, check.then_some(generation));
        if changed {
            profile.shared.wake.notify_all();
        }
        changed
    })
}

#[no_mangle]
unsafe extern "C" fn catj_words_learn(
    profile: &Profile,
    generation: u64,
    previous: Bytes,
    segments: *const SegmentView,
    len: usize,
) {
    guard((), || {
        if !(1..=32).contains(&len) {
            return;
        }
        let mut prev = std::str::from_utf8(unsafe { previous.as_slice() }).unwrap_or_default();
        let mut state = profile.shared.lock();
        if state.exited || state.clear_revision != generation {
            return;
        }
        let mut changed = false;
        for segment in unsafe { crate::slice(segments, len) } {
            let reading =
                std::str::from_utf8(unsafe { segment.reading.as_slice() }).unwrap_or_default();
            let value =
                std::str::from_utf8(unsafe { segment.value.as_slice() }).unwrap_or_default();
            let accepted = state.contents.words.learn(reading, value, prev);
            changed |= accepted;
            prev = if accepted { value } else { "" };
        }
        if changed {
            state.revision += 1;
            drop(state);
            profile.shared.wake.notify_all();
        }
    })
}

#[no_mangle]
unsafe extern "C" fn catj_words_lookup(
    profile: &Profile,
    reading: Bytes,
    previous: Bytes,
    output: *mut c_void,
    emit: extern "C" fn(*mut c_void, SegmentView, u32, u32),
) {
    guard((), || {
        let Ok(query) = std::str::from_utf8(unsafe { reading.as_slice() }) else {
            return;
        };
        let prev = std::str::from_utf8(unsafe { previous.as_slice() }).unwrap_or_default();
        // A concurrent update should never stall a keystroke.
        let Ok(state) = profile.shared.state.try_lock() else {
            return;
        };
        let snapshot = state.contents.words.clone();
        drop(state);
        for word in snapshot.lookup(query, prev) {
            emit(
                output,
                SegmentView {
                    reading: word.reading.as_bytes().into(),
                    value: word.value.as_bytes().into(),
                },
                word.hits,
                word.paired(prev),
            );
        }
    })
}

#[no_mangle]
unsafe extern "C" fn catj_words_forget(profile: &Profile, reading: Bytes, value: Bytes) -> bool {
    guard(false, || {
        let Ok(key) = std::str::from_utf8(unsafe { reading.as_slice() }) else {
            return false;
        };
        let Ok(value) = std::str::from_utf8(unsafe { value.as_slice() }) else {
            return false;
        };
        let changed = profile.shared.lock().forget_word(key, value);
        if changed {
            profile.shared.wake.notify_all();
        }
        changed
    })
}

#[no_mangle]
unsafe extern "C" fn catj_history_record(
    profile: &Profile,
    entry: CorrectionView,
    generation: u64,
) -> bool {
    guard(false, || {
        let mut state = profile.shared.lock();
        if state.exited || state.clear_revision != generation {
            return false;
        }
        let Some(entry) = correction::normalized(unsafe { entry.borrowed() }) else {
            return false;
        };
        state.contents.record(entry);
        state.corrections_revision += 1;
        state.revision += 1;
        drop(state);
        profile.shared.wake.notify_all();
        true
    })
}

#[no_mangle]
extern "C" fn catj_history_text(
    profile: &Profile,
    known: Option<&mut u64>,
    output: *mut c_void,
    emit: extern "C" fn(*mut c_void, Bytes),
) {
    let state = profile.shared.lock();
    if let Some(known) = known {
        if *known == state.text_revision {
            return;
        }
        *known = state.text_revision;
    }
    emit(output, state.contents.text.as_bytes().into());
}

#[no_mangle]
extern "C" fn catj_history_corrections(
    profile: &Profile,
    known: &mut u64,
    output: *mut c_void,
    emit: extern "C" fn(*mut c_void, *const CorrectionView, usize),
) {
    let state = profile.shared.lock();
    if *known == state.corrections_revision {
        return;
    }
    let views: Vec<_> = state
        .contents
        .corrections
        .iter()
        .map(CorrectionView::from)
        .collect();
    emit(output, views.as_ptr(), views.len());
    *known = state.corrections_revision;
}

#[no_mangle]
extern "C" fn catj_history_clear(profile: &Profile) -> bool {
    guard(false, || {
        let _gate = profile.clear_gate.lock().unwrap_or_else(|p| p.into_inner());
        let mut state = profile.shared.lock();
        let target = state.clear();
        profile.shared.wake.notify_all();
        state = profile
            .shared
            .wake
            .wait_while(state, |s| s.completed_clear < target && !s.exited)
            .unwrap_or_else(|p| p.into_inner());
        state.completed_clear >= target && state.clear_succeeded
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn startup_deletions_end_at_restore_or_clear() {
        for clear in [false, true] {
            let mut state = State {
                pending_word_deletions: Some(BTreeSet::new()),
                ..State::default()
            };
            assert!(state.contents.words.learn("かみ", "紙", ""));
            assert!(!state.forget_word("かみ", "神"));
            assert!(state.forget_word("かみ", "紙"));
            assert!(!state.forget_word("かみ", "紙"));
            if clear {
                state.clear();
            } else {
                let mut disk = Contents::default();
                disk.words.learn("かみ", "紙", "印刷");
                disk.words.learn("かみ", "神", "神社");
                state.merge(disk);
                let matches = state.contents.words.lookup("かみ", "");
                assert_eq!(matches.len(), 1);
                assert_eq!(&*matches[0].value, "神");
            }
            assert!(state.pending_word_deletions.is_none());
            assert!(state.contents.words.learn("かみ", "紙", ""));
            assert!(state.forget_word("かみ", "紙"));
            assert!(state.pending_word_deletions.is_none());
        }
    }

    #[test]
    fn stopped_worker_cannot_acknowledge_new_text() {
        let mut state = State {
            exited: true,
            ..State::default()
        };
        assert!(!state.append("字", true, None));
        assert!(state.contents.text.is_empty());
    }

    fn change(accepted: &[u8]) -> Correction {
        Correction {
            reading: b"kana".to_vec(),
            rejected: b"A".to_vec(),
            accepted: accepted.to_vec(),
            ..Default::default()
        }
    }

    #[test]
    fn full_history_replaces_the_matching_key_before_evicting_the_oldest() {
        let mut contents = Contents::default();
        let entry = |n: usize, accepted: &[u8]| Correction {
            preceding_reading: n.to_string().into_bytes(),
            ..change(accepted)
        };
        for i in 0..correction::MAX_ENTRIES {
            contents.record(entry(i, b"B"));
        }
        contents.record(entry(1, b"C"));
        assert_eq!(contents.corrections.len(), correction::MAX_ENTRIES);
        assert_eq!(contents.corrections[0], entry(0, b"B"));
        assert_eq!(contents.corrections.last(), Some(&entry(1, b"C")));
        contents.record(entry(correction::MAX_ENTRIES, b"D"));
        assert_eq!(contents.corrections.len(), correction::MAX_ENTRIES);
        assert_eq!(contents.corrections[0], entry(2, b"B"));
    }

    #[test]
    fn byte_window_matches_full_concat_at_every_scalar_boundary() {
        for prefix in ["", "a", "あ", "🐱", "a🐱あ"] {
            for new_run in [true, false] {
                for gap in 0..12 {
                    let suffix = "x".repeat(MAX_TEXT + 2 - gap);
                    let mut full = prefix.to_string();
                    if !full.is_empty() && new_run {
                        full.push('\n');
                    }
                    full.push_str(&suffix);
                    let mut expected = full.as_str();
                    while expected.len() > MAX_TEXT {
                        expected = &expected[expected.chars().next().unwrap().len_utf8()..];
                    }
                    let mut contents = Contents::default();
                    contents.append(prefix, false);
                    assert_eq!(contents.append(&suffix, new_run), full.len() > MAX_TEXT);
                    assert_eq!(contents.text, expected);
                }
            }
        }
    }

    #[test]
    fn v2_layout_is_unchanged_and_bad_corrections_are_preserved_on_disk() {
        let bytes = b"\x03\0\0\0abcCATJC1\x01\0\x04\0kana\x01\0A\x01\0B\0\0\0\0";
        let contents = Contents::decode(bytes, false).unwrap();
        assert_eq!(contents.text, "abc");
        assert_eq!(contents.corrections.as_slice(), &[change(b"B")]);
        assert_eq!(contents.encode(), bytes);
        for end in 0..bytes.len() {
            let status = Contents::decode(&bytes[..end], false).err();
            assert_eq!(
                status,
                Some(if end < 7 {
                    Status::Corrupt
                } else {
                    Status::Unsupported
                })
            );
        }
        assert_eq!(Contents::decode(b"\xff", true).err(), Some(Status::Corrupt));
        let mut invalid_utf8 = bytes.to_vec();
        invalid_utf8[4] = 0xff;
        assert_eq!(
            Contents::decode(&invalid_utf8, false).err(),
            Some(Status::Corrupt)
        );
    }

    #[test]
    fn late_restore_does_not_fill_a_truncated_partial_scalar_or_revert_a_correction() {
        let mut state = State::default();
        let suffix = "x".repeat(MAX_TEXT - 1);
        assert!(state.append(&format!("🐱{suffix}"), true, Some(0)));
        state.contents.record(change(b"B"));
        let mut restored = Contents::default();
        restored.append("earlier", false);
        restored.record(change(b"C"));
        state.merge(restored);
        assert_eq!(state.contents.text, suffix);
        assert_eq!(state.contents.corrections.as_slice(), &[change(b"B")]);
        let generation = state.clear();
        assert!(!state.append("stale", false, Some(0)));
        assert!(state.append("fresh", true, Some(generation)));
        assert_eq!(state.contents.text, "fresh");
        assert!(state.contents.corrections.is_empty());
    }
}
