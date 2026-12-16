//! UI Automation policy. COM objects stay on the reader's MTA thread.
//! The only cross-thread data is the request identity and bounded UTF-16.
//! No raw pointers into a provider, protobuf or Rust allocation are retained.

use crate::{guard, slice};
use std::ffi::c_void;
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::{Condvar, Mutex};
use std::time::{Duration, Instant};

const LEASE_GRACE: Duration = Duration::from_millis(240);
const LEASE_RETRY: Duration = Duration::from_millis(30);
const SNAPSHOT_TTL: Duration = Duration::from_secs(1);
const SCAN_BUDGET: Duration = Duration::from_millis(160);
// Leave the second half for hit testing, rechecking focus and reading text.
const READ_RESERVE: Duration = Duration::from_millis(80);
const TEXT_LIMIT: usize = 256;

#[derive(Clone, Copy, Default, Debug, PartialEq, Eq)]
#[repr(C)]
struct Point {
    x: i32,
    y: i32,
}

// Mirror CatjCaptureTarget in visible_text.h. The caret moves independently
// of the target and must not extend the initial lease grace period.
#[derive(Clone, Copy, Default)]
#[repr(C)]
struct Target {
    session: u64,
    window: u64,
    lease: u64,
    revision: i32,
    process: u32,
    thread: u32,
    caret: Point,
    has_caret: bool,
    include_visible: bool,
}
const _: () = assert!(std::mem::size_of::<Target>() == 48);

impl Target {
    fn matches(&self, other: &Self) -> bool {
        self.session == other.session
            && self.window == other.window
            && self.lease == other.lease
            && self.revision == other.revision
            && self.process == other.process
            && self.thread == other.thread
            && self.include_visible == other.include_visible
    }
}

#[derive(Clone, Copy)]
struct Request {
    target: Target,
    generation: u64,
    created: Instant,
}

struct Part {
    text: Vec<u16>,
    left_clipped: bool,
    right_clipped: bool,
}

#[derive(Default)]
struct Capture {
    caret: Option<Point>,
    before: Option<Part>,
    after: Option<Part>,
    lines: Vec<Part>,
}

struct Snapshot {
    capture: Capture,
    expiry: Instant,
    events: u64,
}

impl Snapshot {
    fn valid(&self, target: &Target, now: Instant, events: u64, dpi: u32) -> bool {
        if now >= self.expiry || self.events != events {
            return false;
        }
        if let Some(caret) = self.capture.caret.filter(|_| target.has_caret) {
            return i64::from(caret.x.abs_diff(target.caret.x)) <= scale(56, dpi)
                && i64::from(caret.y.abs_diff(target.caret.y)) <= scale(20, dpi);
        }
        true
    }
}

#[derive(Default)]
struct State {
    pending: Option<Request>,
    ready: Option<Snapshot>,
}

struct Worker {
    state: Mutex<State>,
    wake: Condvar,
    generation: AtomicU64,
    events: AtomicU64,
}

impl Worker {
    const fn new() -> Self {
        Self {
            state: Mutex::new(State {
                pending: None,
                ready: None,
            }),
            wake: Condvar::new(),
            generation: AtomicU64::new(0),
            events: AtomicU64::new(0),
        }
    }

    fn schedule(&self, target: Target) {
        if target.session == 0 || target.lease == 0 || target.window == 0 {
            return;
        }
        let Ok(mut state) = self.state.lock() else {
            return;
        };
        if let Some(request) = state.pending.as_mut().filter(|r| r.target.matches(&target)) {
            request.target = target;
            return;
        }
        state.ready = None;
        state.pending = Some(Request {
            target,
            generation: self
                .generation
                .fetch_add(1, Ordering::SeqCst)
                .wrapping_add(1),
            created: Instant::now(),
        });
        self.wake.notify_one();
    }

    fn discard(&self, session: u64) {
        let Ok(mut state) = self.state.lock() else {
            return;
        };
        if state
            .pending
            .is_some_and(|r| session == 0 || r.target.session == session)
        {
            self.generation.fetch_add(1, Ordering::SeqCst);
            *state = State::default();
            self.wake.notify_one();
        }
    }

    fn current(&self, generation: u64) -> bool {
        self.generation.load(Ordering::SeqCst) == generation
    }

    fn current_capture(&self, generation: u64, epoch: u64) -> bool {
        self.current(generation) && self.events.load(Ordering::SeqCst) == epoch
    }

    fn merge(&self, target: &Target, dpi: u32, accept: impl FnOnce(&Capture)) {
        // A blocked provider must not stall the key processing thread.
        let Ok(state) = self.state.try_lock() else {
            return;
        };
        let (Some(request), Some(ready)) = (&state.pending, &state.ready) else {
            return;
        };
        if request.target.matches(target)
            && ready.valid(
                target,
                Instant::now(),
                self.events.load(Ordering::SeqCst),
                dpi,
            )
        {
            accept(&ready.capture);
        }
    }

    fn run(&self, reader: &Reader) {
        let mut last_target = 0;
        let mut last_lease = 0;
        let mut next = Instant::now();
        let Ok(mut state) = self.state.lock() else {
            return;
        };
        loop {
            let Some(request) = state.pending else {
                drop(state);
                (reader.reset)(reader.object);
                let Ok(lock) = self.state.lock() else { return };
                let Ok(lock) = self.wake.wait_while(lock, |s| s.pending.is_none()) else {
                    return;
                };
                state = lock;
                continue;
            };
            let now = Instant::now();
            if request.generation == last_target && now < next {
                let Ok((lock, _)) = self.wake.wait_timeout(state, next - now) else {
                    return;
                };
                state = lock;
                continue;
            }

            let target = &request.target;
            let epoch = self.events.load(Ordering::SeqCst);
            let started = Instant::now();
            drop(state);
            if !(reader.foreground)(target) || !(reader.leased)(target) {
                let Ok(lock) = self.state.lock() else { return };
                state = lock;
                if self.current(request.generation) {
                    state.ready = None;
                    // Allow TSF to install its first preedit. A previously
                    // active lease is invalid immediately when revoked.
                    if request.awaiting_lease(last_lease, Instant::now())
                        && (reader.foreground)(target)
                    {
                        let Ok((lock, _)) = self.wake.wait_timeout(state, LEASE_RETRY) else {
                            return;
                        };
                        state = lock;
                    } else {
                        state.pending = None;
                    }
                }
                continue;
            }
            last_lease = request.generation;
            let mut capture = Capture::default();
            let ok = (reader.read)(
                reader.object,
                target,
                request.generation,
                epoch,
                last_target != request.generation,
                (&mut capture as *mut Capture).cast(),
            );
            last_target = request.generation;
            next = Instant::now() + Duration::from_millis(if ok { 225 } else { 120 });
            let Ok(lock) = self.state.lock() else { return };
            state = lock;
            if self.current(request.generation) {
                state.ready =
                    (ok && (reader.leased)(target) && epoch == self.events.load(Ordering::SeqCst))
                        .then_some(Snapshot {
                            capture,
                            expiry: started + SNAPSHOT_TTL,
                            events: epoch,
                        });
            }
        }
    }
}

impl Request {
    fn awaiting_lease(&self, last_lease: u64, now: Instant) -> bool {
        self.generation != last_lease && now < self.created + LEASE_GRACE
    }
}

// The C++ apartment owns every callback and its reader for the entire run.
// Read receives a borrowed Capture handle valid only within that one call.
#[repr(C)]
struct Reader {
    object: *mut c_void,
    reset: extern "C" fn(*mut c_void),
    foreground: extern "C" fn(&Target) -> bool,
    leased: extern "C" fn(&Target) -> bool,
    read: extern "C" fn(*mut c_void, &Target, u64, u64, bool, *mut c_void) -> bool,
}

static WORKER: Worker = Worker::new();

#[no_mangle]
extern "C" fn catj_capture_schedule(target: &Target) {
    guard((), || WORKER.schedule(*target))
}

#[no_mangle]
extern "C" fn catj_capture_discard(session: u64) {
    guard((), || WORKER.discard(session))
}

#[no_mangle]
extern "C" fn catj_capture_run(reader: &Reader) {
    guard((), || WORKER.run(reader))
}

#[no_mangle]
extern "C" fn catj_capture_current(generation: u64, epoch: u64) -> bool {
    WORKER.current_capture(generation, epoch)
}

#[no_mangle]
extern "C" fn catj_capture_invalidate() {
    WORKER.events.fetch_add(1, Ordering::SeqCst);
}

#[repr(u8)]
enum Field {
    Normal,
    Preceding,
    CaretContext,
    Following,
    First,
    Second,
}
type Store = extern "C" fn(*mut c_void, Field, *const u16, usize, bool, bool);

// The callback must copy the slice before returning. TSF data takes
// precedence over UIA data, including a known empty side of the field.
#[no_mangle]
extern "C" fn catj_capture_merge(
    target: &Target,
    dpi: u32,
    has_before: bool,
    has_after: bool,
    context: *mut c_void,
    store: Store,
) {
    guard((), || {
        WORKER.merge(target, dpi, |capture| {
            let send = |field, part: &Part| {
                store(
                    context,
                    field,
                    part.text.as_ptr(),
                    part.text.len(),
                    part.left_clipped,
                    part.right_clipped,
                );
            };
            store(context, Field::Normal, std::ptr::null(), 0, false, false);
            if let Some(before) = capture.before.as_ref().filter(|_| !has_before) {
                send(Field::Preceding, before);
            }
            if capture.after.is_some() || !capture.lines.is_empty() {
                store(
                    context,
                    Field::CaretContext,
                    std::ptr::null(),
                    0,
                    false,
                    false,
                );
            }
            if let Some(after) = capture.after.as_ref().filter(|_| !has_after) {
                send(Field::Following, after);
            }
            if target.include_visible {
                for (field, part) in [Field::First, Field::Second]
                    .into_iter()
                    .zip(&capture.lines)
                {
                    send(field, part);
                }
            }
        })
    })
}

// 'result' is exclusively borrowed from the read callback above. The
// UTF-16 input is a BSTR owned by C++ and can be null only if len == 0.
#[no_mangle]
unsafe extern "C" fn catj_capture_caret(result: *mut c_void, caret: Point) {
    unsafe { (*result.cast::<Capture>()).caret = Some(caret) };
}

#[no_mangle]
extern "C" fn catj_capture_limit(before: bool) -> i32 {
    if before {
        1024
    } else {
        512
    }
}

#[no_mangle]
unsafe extern "C" fn catj_capture_side(
    result: *mut c_void,
    before: bool,
    text: *const u16,
    len: usize,
    clipped: bool,
) {
    guard((), || {
        // GetText truncates on the right. Refuse an oversized side rather
        // than retaining the wrong end of the field.
        if len > catj_capture_limit(before) as usize {
            return;
        }
        let capture = unsafe { &mut *result.cast::<Capture>() };
        let side = if before {
            &mut capture.before
        } else {
            &mut capture.after
        };
        *side = Some(Part {
            text: unsafe { slice(text, len) }.to_vec(),
            left_clipped: before && clipped,
            right_clipped: !before && clipped,
        });
    });
}

fn fragment(text: &[u16], left: bool, right: bool) -> Option<Part> {
    let line_break = |c: u16| matches!(c, 10 | 13 | 0x2028 | 0x2029);
    let end = text.iter().rposition(|&c| !line_break(c))?;
    let value = &text[..=end];
    if value.iter().all(|&c| matches!(c, 9 | 32 | 0x3000))
        || value.iter().any(|&c| line_break(c) || c == 0xfffc)
    {
        return None;
    }
    Some(Part {
        text: value.to_vec(),
        left_clipped: left,
        right_clipped: right,
    })
}

#[no_mangle]
unsafe extern "C" fn catj_capture_line(
    result: *mut c_void,
    text: *const u16,
    len: usize,
    left: bool,
    right: bool,
) {
    guard((), || {
        let capture = unsafe { &mut *result.cast::<Capture>() };
        if capture.lines.len() == 2 {
            return;
        }
        let value = unsafe { slice(text, len.min(TEXT_LIMIT)) };
        if let Some(part) = fragment(value, left, right || len >= TEXT_LIMIT) {
            capture.lines.push(part);
        }
    });
}

// UIA rectangles and points use screen coordinates (Windows LONG).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
struct Rect {
    left: i32,
    top: i32,
    right: i32,
    bottom: i32,
}

impl Rect {
    fn from_uia(values: &[f64; 4]) -> Option<Self> {
        let [x, y, width, height] = *values;
        if values
            .iter()
            .any(|v| !v.is_finite() || v.abs() > 1_000_000.0)
            || width < 0.0
            || height <= 0.0
        {
            return None;
        }
        Some(Self {
            left: x.floor() as i32,
            top: y.floor() as i32,
            right: (x + width).ceil() as i32,
            bottom: (y + height).ceil() as i32,
        })
    }

    fn contains(self, p: Point) -> bool {
        (self.left..self.right).contains(&p.x) && (self.top..self.bottom).contains(&p.y)
    }

    fn intersect(self, other: Self) -> Option<Self> {
        let rect = Self {
            left: self.left.max(other.left),
            top: self.top.max(other.top),
            right: self.right.min(other.right),
            bottom: self.bottom.min(other.bottom),
        };
        (rect.left < rect.right && rect.top < rect.bottom).then_some(rect)
    }

    // Match std::midpoint for negative coordinates too (round toward top).
    fn at(self, x: i32) -> Point {
        let y = i64::from(self.top) + (i64::from(self.bottom) - i64::from(self.top)) / 2;
        Point { x, y: y as i32 }
    }

    fn distance(self, caret: Point) -> (u128, i32, i32) {
        let dx = u128::from(caret.x.abs_diff(caret.x.clamp(self.left, self.right)));
        let dy = u128::from(caret.y.abs_diff(caret.y.clamp(self.top, self.bottom)));
        (dx * dx + dy * dy, self.top, self.left)
    }

    fn hit_tests(self, edit: Self) -> Option<[Point; 3]> {
        // Rounded glyph bounds can extend beyond the rendered characters.
        if self.intersect(edit).is_some() || self.left >= self.right || self.top >= self.bottom {
            return None;
        }
        let width = self.right.abs_diff(self.left);
        let middle = self.left + ((width - 1) / 2) as i32;
        let inset = (width / 8).min(4) as i32;
        Some([
            self.at((self.left + inset).min(middle)),
            self.at(middle),
            self.at((self.right - 1 - inset).max(middle)),
        ])
    }
}

// Equivalent to MulDiv(dips, dpi, 96) for valid Windows DPIs. Keep the
// intermediate products wide for negative monitor coordinates.
fn scale(dips: i32, dpi: u32) -> i64 {
    let product = i64::from(dips) * i64::from(dpi);
    (product + 48 * product.signum()) / 96
}

fn offset(caret: Point, x: i32, y: i32, dpi: u32) -> Option<Point> {
    Some(Point {
        x: (i64::from(caret.x) + scale(x, dpi)).try_into().ok()?,
        y: (i64::from(caret.y) + scale(y, dpi)).try_into().ok()?,
    })
}

fn nearby(document: Rect, client: Rect, caret: Point, dpi: u32) -> Option<Rect> {
    if dpi == 0 {
        return None;
    }
    let start = offset(caret, -360, -240, dpi)?;
    let end = offset(caret, 360, 96, dpi)?;
    document.intersect(client)?.intersect(Rect {
        left: start.x,
        top: start.y,
        right: end.x,
        bottom: end.y,
    })
}

fn assign<T>(out: &mut T, value: Option<T>) -> bool {
    if let Some(value) = value {
        *out = value;
        true
    } else {
        false
    }
}

#[no_mangle]
extern "C" fn catj_visible_rectangle(values: &[f64; 4], out: &mut Rect) -> bool {
    assign(out, Rect::from_uia(values))
}

#[no_mangle]
extern "C" fn catj_visible_area(
    document: Rect,
    client: Rect,
    caret: Point,
    dpi: u32,
    out: &mut Rect,
) -> bool {
    assign(out, nearby(document, client, caret, dpi))
}

#[no_mangle]
extern "C" fn catj_visible_hits(bounds: Rect, edit: Rect, out: &mut [Point; 3]) -> bool {
    assign(out, bounds.hit_tests(edit))
}

#[no_mangle]
extern "C" fn catj_visible_edge(bounds: Rect, left: bool) -> Point {
    bounds.at(if left { bounds.left } else { bounds.right })
}

#[no_mangle]
extern "C" fn catj_visible_clip(bounds: Rect, area: Rect, start: bool, out: &mut Point) -> bool {
    let x = if start && bounds.left < area.left {
        area.left.saturating_add(1)
    } else if !start && bounds.right > area.right {
        area.right.saturating_sub(1)
    } else {
        return false;
    };
    *out = bounds.at(x);
    true
}

const X: [i32; 5] = [0, -120, 120, -280, 280];
const Y: [i32; 15] = [
    -16, -32, -48, -64, 16, 32, -80, -96, 48, -120, 64, -144, -168, -192, -224,
];

// No COM pointers are stored. Keep the index of each accepted range in the
// caller's vector across sorting and use that index as the final tie-break.
struct Scan {
    area: Rect,
    edit: Rect,
    caret: Point,
    dpi: u32,
    deadline: Instant,
    sample: usize,
    lines: Vec<(Rect, usize)>,
    reading: bool,
}

impl Scan {
    fn new(area: Rect, edit: Rect, caret: Point, dpi: u32) -> Self {
        Self {
            area,
            edit,
            caret,
            dpi,
            deadline: Instant::now() + SCAN_BUDGET,
            sample: 0,
            lines: Vec::new(),
            reading: false,
        }
    }

    fn point(&mut self, now: Instant) -> Option<Point> {
        if self.reading || now + READ_RESERVE >= self.deadline {
            return None;
        }
        while self.sample < X.len() * Y.len() {
            let i = self.sample;
            self.sample += 1;
            let p = offset(self.caret, X[i / Y.len()], Y[i % Y.len()], self.dpi)?;
            if self.area.contains(p) && !self.edit.contains(p) {
                return Some(p);
            }
        }
        None
    }

    fn add(&mut self, bounds: Rect) -> bool {
        if self.reading
            || bounds.intersect(self.area) != Some(bounds)
            || self.lines.iter().any(|(known, _)| *known == bounds)
        {
            return false;
        }
        self.lines.push((bounds, self.lines.len()));
        true
    }

    fn next(&mut self) -> Option<usize> {
        if !self.reading {
            self.reading = true;
            self.lines.sort_unstable_by_key(|(rect, id)| {
                std::cmp::Reverse((rect.distance(self.caret), *id))
            });
        }
        if Instant::now() >= self.deadline {
            return None;
        }
        self.lines.pop().map(|(_, index)| index)
    }
}

// The COM adapter owns this handle for one scan. It borrows it exclusively
// on the same thread and releases it exactly once via its unique_ptr deleter.
#[no_mangle]
extern "C" fn catj_scan_begin(area: Rect, edit: Rect, caret: Point, dpi: u32) -> *mut c_void {
    guard(std::ptr::null_mut(), || {
        Box::into_raw(Box::new(Scan::new(area, edit, caret, dpi))).cast()
    })
}

#[no_mangle]
unsafe extern "C" fn catj_scan_end(handle: *mut c_void) {
    unsafe { drop(Box::from_raw(handle.cast::<Scan>())) }
}

#[no_mangle]
unsafe extern "C" fn catj_scan_point(handle: *mut c_void, out: &mut Point) -> bool {
    guard(false, || {
        assign(
            out,
            unsafe { &mut *handle.cast::<Scan>() }.point(Instant::now()),
        )
    })
}

#[no_mangle]
unsafe extern "C" fn catj_scan_add(handle: *mut c_void, bounds: Rect) -> bool {
    guard(false, || unsafe { &mut *handle.cast::<Scan>() }.add(bounds))
}

#[no_mangle]
unsafe extern "C" fn catj_scan_active(handle: *const c_void) -> bool {
    Instant::now() < unsafe { &*handle.cast::<Scan>() }.deadline
}

#[no_mangle]
unsafe extern "C" fn catj_scan_next(
    handle: *mut c_void,
    result: *const c_void,
    out: &mut usize,
) -> i32 {
    guard(0, || {
        let capture = unsafe { &*result.cast::<Capture>() };
        if capture.lines.len() < 2 && assign(out, unsafe { &mut *handle.cast::<Scan>() }.next()) {
            TEXT_LIMIT as i32
        } else {
            0
        }
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    fn target() -> Target {
        Target {
            session: 1,
            window: 2,
            lease: 3,
            revision: -4,
            process: 5,
            thread: 6,
            caret: Point { x: -10, y: 30 },
            has_caret: true,
            include_visible: true,
        }
    }

    #[test]
    fn identity_includes_every_permission_but_not_the_moving_caret() {
        let worker = Worker::new();
        let initial = target();
        for invalid in [
            Target {
                session: 0,
                ..initial
            },
            Target {
                lease: 0,
                ..initial
            },
            Target {
                window: 0,
                ..initial
            },
        ] {
            worker.schedule(invalid);
            assert!(worker.state.lock().unwrap().pending.is_none());
        }
        worker.schedule(initial);
        let original = worker.state.lock().unwrap().pending.unwrap();
        let moved = Target {
            has_caret: false,
            caret: Point::default(),
            ..initial
        };
        worker.schedule(moved);
        let updated = worker.state.lock().unwrap().pending.unwrap();
        assert_eq!(updated.generation, original.generation);
        assert_eq!(updated.created, original.created);
        assert_eq!(updated.target.caret, moved.caret);
        assert!(updated.awaiting_lease(0, original.created + Duration::from_millis(239)));
        assert!(!updated.awaiting_lease(0, original.created + LEASE_GRACE));
        assert!(!updated.awaiting_lease(updated.generation, original.created));
        for other in [
            Target {
                session: 10,
                ..initial
            },
            Target {
                window: 10,
                ..initial
            },
            Target {
                lease: 10,
                ..initial
            },
            Target {
                revision: 10,
                ..initial
            },
            Target {
                process: 10,
                ..initial
            },
            Target {
                thread: 10,
                ..initial
            },
            Target {
                include_visible: false,
                ..initial
            },
        ] {
            assert!(!initial.matches(&other));
        }
        worker.discard(2);
        assert!(worker.current(original.generation));
        worker.discard(1);
        assert!(!worker.current(original.generation));
        worker.schedule(initial);
        worker.discard(0);
        assert!(worker.state.lock().unwrap().pending.is_none());
    }

    #[test]
    fn a_read_is_cancelled_by_either_an_event_or_a_discard() {
        let worker = Worker::new();
        worker.schedule(target());
        let generation = worker.state.lock().unwrap().pending.unwrap().generation;
        assert!(worker.current_capture(generation, 0));
        worker.events.fetch_add(1, Ordering::SeqCst);
        assert!(!worker.current_capture(generation, 0));
        assert!(worker.current_capture(generation, 1));
        worker.discard(0);
        assert!(!worker.current_capture(generation, 1));
    }

    #[test]
    fn stale_distant_or_invalidated_snapshots_are_never_reused() {
        let start = Instant::now();
        let original = target();
        let snapshot = Snapshot {
            capture: Capture {
                caret: Some(original.caret),
                ..Default::default()
            },
            expiry: start + SNAPSHOT_TTL,
            events: 15,
        };
        assert!(!snapshot.valid(&original, start + SNAPSHOT_TTL, 15, 96));
        assert!(!snapshot.valid(&original, start, 16, 96));
        let mut moved = original;
        moved.caret.x += 84;
        moved.caret.y -= 30;
        assert!(snapshot.valid(&moved, start, 15, 144));
        moved.caret.y -= 1;
        assert!(!snapshot.valid(&moved, start, 15, 144));
        moved.caret.x = i32::MAX;
        moved.caret.y = 0;
        assert!(!snapshot.valid(&moved, start, 15, 144));
        moved.has_caret = false;
        assert!(snapshot.valid(&moved, start, 15, 144));
    }

    #[test]
    fn merge_never_waits_for_a_busy_worker_or_exposes_an_old_session() {
        let worker = Worker::new();
        let original = target();
        worker.schedule(original);
        let mut state = worker.state.lock().unwrap();
        state.ready = Some(Snapshot {
            capture: Capture::default(),
            expiry: Instant::now() + Duration::from_secs(60),
            events: 0,
        });
        worker.merge(&original, 96, |_| panic!("worker is busy"));
        drop(state);
        let mut available = false;
        worker.merge(&original, 96, |_| available = true);
        assert!(available);
        let other = Target {
            session: 2,
            ..original
        };
        worker.merge(&other, 96, |_| panic!("wrong session"));
        worker.events.fetch_add(1, Ordering::Relaxed);
        worker.merge(&original, 96, |_| panic!("edit occurred"));
        worker.schedule(other);
        assert!(worker.state.lock().unwrap().ready.is_none());
    }

    #[test]
    fn field_sides_reject_overflow_but_preserve_known_empty_data() {
        let mut capture = Capture::default();
        let handle = (&mut capture as *mut Capture).cast();
        let text = vec![0xd800u16; 1025];
        unsafe {
            catj_capture_side(handle, true, text.as_ptr(), 1025, false);
            catj_capture_side(handle, false, text.as_ptr(), 513, true);
            assert!(capture.before.is_none() && capture.after.is_none());
            catj_capture_side(handle, true, text.as_ptr(), 1024, true);
            catj_capture_side(handle, false, std::ptr::null(), 0, false);
        }
        let before = capture.before.unwrap();
        assert!(before.left_clipped);
        assert_eq!(before.text, text[..1024]);
        assert!(capture.after.unwrap().text.is_empty());
    }

    #[test]
    fn filters_visible_lines_at_utf16_boundary_and_retains_only_two() {
        let mut capture = Capture::default();
        let handle = (&mut capture as *mut Capture).cast();
        for s in [
            "",
            " \t　\n",
            "先\r後",
            "先\u{2028}後",
            "物\u{fffc}",
            "猫\r\n\u{2028}\u{2029}",
        ] {
            let text: Vec<u16> = s.encode_utf16().collect();
            unsafe { catj_capture_line(handle, text.as_ptr(), text.len(), true, false) };
        }
        assert_eq!(capture.lines.len(), 1);
        let first = &capture.lines[0];
        assert_eq!(first.text, ['猫' as u16]);
        assert!(first.left_clipped && !first.right_clipped);
        let mut text = [65u16; 257];
        text[255] = 10;
        text[256] = 0xfffc;
        for _ in 0..2 {
            unsafe { catj_capture_line(handle, text.as_ptr(), text.len(), false, false) };
        }
        assert_eq!(capture.lines.len(), 2);
        assert_eq!(capture.lines[1].text.len(), 255);
        assert!(capture.lines[1].right_clipped);
    }

    fn rect(left: i32, top: i32, right: i32, bottom: i32) -> Rect {
        Rect {
            left,
            top,
            right,
            bottom,
        }
    }

    #[test]
    fn validates_uia_geometry_and_checks_inside_glyphs() {
        for invalid in [f64::NAN, f64::INFINITY, -1_000_001.0] {
            assert!(Rect::from_uia(&[invalid, 1.0, 1.0, 1.0]).is_none());
        }
        assert!(Rect::from_uia(&[1.0, 1.0, 1.0, 0.0]).is_none());
        let bounds = Rect::from_uia(&[-20.1, -9.1, 40.2, 8.1]).unwrap();
        assert_eq!(bounds, rect(-21, -10, 21, -1));
        assert_eq!(bounds.hit_tests(rect(0, -5, 10, 5)), None);
        assert_eq!(
            bounds.hit_tests(rect(0, -1, 10, 5)).unwrap(),
            [
                Point { x: -17, y: -6 },
                Point { x: -1, y: -6 },
                Point { x: 16, y: -6 },
            ]
        );
        let slim = rect(-1, -1, 0, 0);
        assert_eq!(
            slim.hit_tests(Rect::default()).unwrap(),
            [Point { x: -1, y: -1 }; 3]
        );
        assert_eq!(scale(-16, 99), -17);
        assert_eq!(scale(16, 99), 17);
    }

    #[test]
    fn slow_sampling_leaves_time_to_read_the_closest_line() {
        let area = rect(-360, -250, 360, 96);
        let mut scan = Scan::new(area, Rect::default(), Point::default(), 96);
        // Keep the real clock used by next() outside the simulated interval.
        scan.deadline += Duration::from_secs(60);
        let mut now = scan.deadline - SCAN_BUDGET;
        while let Some(p) = scan.point(now) {
            assert!(scan.add(rect(p.x, p.y, p.x + 10, p.y + 10)));
            now += Duration::from_millis(3);
        }
        assert!(scan.sample < X.len() * Y.len());
        assert!(now + Duration::from_millis(75) < scan.deadline);
        assert_eq!(scan.next(), Some(0));
        scan.deadline = Instant::now();
        assert_eq!(scan.next(), None);
    }

    #[test]
    fn samples_inside_viewport_excluding_the_edit_and_orders_nearest_first() {
        let caret = Point::default();
        let document = rect(-600, -300, 500, 100);
        let client = rect(-400, -200, 400, 150);
        assert!(nearby(document, client, caret, 0).is_none());
        let area = nearby(document, client, caret, 96).unwrap();
        assert_eq!(area, rect(-360, -200, 360, 96));
        let edit = rect(-10, -20, 10, 10);
        let mut scan = Scan::new(area, edit, caret, 96);
        scan.deadline += Duration::from_secs(60);
        assert_eq!(scan.point(Instant::now()), Some(Point { x: 0, y: -32 }));
        while let Some(p) = scan.point(Instant::now()) {
            assert!(area.contains(p) && !edit.contains(p));
        }
        assert!(!scan.add(rect(0, -300, 10, -250)));
        assert!(scan.add(rect(0, -80, 10, -60)));
        assert!(scan.add(rect(0, 20, 10, 30)));
        assert!(!scan.add(rect(0, 20, 10, 30)));
        assert!(scan.add(rect(0, 20, 20, 30)));
        assert!(scan.add(rect(0, -28, 10, -20)));
        assert_eq!(scan.next(), Some(3));
        assert_eq!(scan.next(), Some(1));
        assert_eq!(scan.next(), Some(2));
        scan.deadline = Instant::now();
        assert_eq!(scan.next(), None);
        assert_eq!(scan.point(Instant::now()), None);
    }
}
