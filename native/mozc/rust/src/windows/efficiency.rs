//! A mapping shared by the server and the settings process. A profile that
//! has never opted in needs no file, and steady-state keys need no file I/O.
use super::{Layout, FORMAT, SIZE};
use crate::windows::{path, suffixed, wide};
use std::ffi::c_void;
use std::fs::{File, OpenOptions, TryLockError};
use std::io::ErrorKind;
use std::os::windows::fs::OpenOptionsExt;
use std::os::windows::io::{AsRawHandle, RawHandle};
use std::path::{Path, PathBuf};
use std::ptr::{null, null_mut, NonNull};
use std::sync::atomic::Ordering::SeqCst;
use std::sync::{Mutex, OnceLock};
use std::time::{Duration, Instant};

const FILE_SHARE_READ_WRITE: u32 = 3;
const FILE_NOTIFY_CHANGE_FILE_NAME: u32 = 1;
const PAGE_READWRITE: u32 = 4;
const FILE_MAP_WRITE: u32 = 2;
const WAIT_OBJECT_0: u32 = 0;
const WAIT_TIMEOUT: u32 = 258;

#[link(name = "kernel32")]
unsafe extern "system" {
    fn FindFirstChangeNotificationW(path: *const u16, subtree: i32, filter: u32) -> RawHandle;
    fn FindNextChangeNotification(handle: RawHandle) -> i32;
    fn FindCloseChangeNotification(handle: RawHandle) -> i32;
    fn WaitForSingleObject(handle: RawHandle, millis: u32) -> u32;
    fn CreateFileMappingW(
        file: RawHandle,
        security: *const c_void,
        protect: u32,
        high: u32,
        low: u32,
        name: *const u16,
    ) -> RawHandle;
    fn CloseHandle(handle: RawHandle) -> i32;
    fn MapViewOfFile(
        section: RawHandle,
        access: u32,
        high: u32,
        low: u32,
        size: usize,
    ) -> *mut c_void;
    fn UnmapViewOfFile(base: *const c_void) -> i32;
    fn FlushViewOfFile(base: *const c_void, size: usize) -> i32;
}

struct Watch(RawHandle);

// SAFETY: the change notification is process-wide, moved only under the
// Log mutex. Never expose the handle to another owner.
unsafe impl Send for Watch {}

impl Watch {
    fn new(directory: &Path) -> Option<Self> {
        let name = wide(directory);
        let handle =
            unsafe { FindFirstChangeNotificationW(name.as_ptr(), 0, FILE_NOTIFY_CHANGE_FILE_NAME) };
        if handle.is_null() || handle as isize == -1 {
            None
        } else {
            Some(Self(handle))
        }
    }

    fn changed(&self) -> Option<bool> {
        match unsafe { WaitForSingleObject(self.0, 0) } {
            WAIT_TIMEOUT => Some(false),
            WAIT_OBJECT_0 if unsafe { FindNextChangeNotification(self.0) } != 0 => Some(true),
            _ => None,
        }
    }
}

impl Drop for Watch {
    fn drop(&mut self) {
        unsafe { FindCloseChangeNotification(self.0) };
    }
}

struct Mapping {
    file: File,
    view: NonNull<Layout>,
}

// SAFETY: the private file handle denies deletion; the section keeps the
// full mapped extent alive. Layout contains only aligned atomic words.
unsafe impl Send for Mapping {}
unsafe impl Sync for Mapping {}

impl Mapping {
    fn map(file: File) -> Option<Self> {
        let section = unsafe {
            CreateFileMappingW(
                file.as_raw_handle(),
                null(),
                PAGE_READWRITE,
                0,
                SIZE as u32,
                null(),
            )
        };
        if section.is_null() {
            return None;
        }
        // A mapped view holds its own reference to the section.
        let base = unsafe { MapViewOfFile(section, FILE_MAP_WRITE, 0, 0, SIZE) };
        unsafe { CloseHandle(section) };
        Some(Self {
            file,
            view: NonNull::new(base.cast())?,
        })
    }

    fn data(&self) -> &Layout {
        // SAFETY: the mapping is page aligned, SIZE bytes long and retained
        // for the duration of this borrow. All bit patterns are valid.
        unsafe { self.view.as_ref() }
    }

    fn initialize(&self, create: bool) -> Result<bool, ()> {
        let layout = self.data();
        if layout.format.load(SeqCst) == FORMAT {
            return Ok(true);
        }
        // A crash after extending the file can leave a blank mapping.
        // Never initialize an unknown format or unmarked nonzero counters.
        if layout.format.load(SeqCst) != 0
            || layout.epoch.load(SeqCst) != 0
            || layout
                .days
                .iter()
                .any(|row| row.read() != super::Day::default())
        {
            return Err(());
        }
        if !create {
            return Ok(false);
        }
        layout.format.store(FORMAT, SeqCst);
        if unsafe { FlushViewOfFile(self.view.as_ptr().cast(), SIZE) } == 0 {
            return Err(());
        }
        Ok(true)
    }
}

impl Drop for Mapping {
    fn drop(&mut self) {
        unsafe { UnmapViewOfFile(self.view.as_ptr().cast()) };
    }
}

// File::try_lock uses LockFileEx and overlaps the first byte locked by
// older releases. Never wait indefinitely for a stalled settings dialog.
fn try_lock(file: &File) -> bool {
    for attempt in 0..4 {
        match file.try_lock() {
            Ok(()) => return true,
            Err(TryLockError::WouldBlock) if attempt < 3 => {
                std::thread::sleep(Duration::from_millis(1))
            }
            Err(_) => return false,
        }
    }
    false
}

struct Unlock<'a>(&'a File);

impl Drop for Unlock<'_> {
    fn drop(&mut self) {
        let _ = self.0.unlock();
    }
}

struct Pending {
    watch: Option<Watch>,
    retry: Option<Instant>,
}

impl Pending {
    fn due(&mut self) -> bool {
        if let Some(watch) = &self.watch {
            match watch.changed() {
                Some(true) => return true,
                Some(false) => {}
                None => {
                    self.watch = None;
                    return true;
                }
            }
        }
        self.retry.is_some_and(|when| Instant::now() >= when)
    }
}

pub(super) struct Log {
    path: PathBuf,
    mapping: OnceLock<Mapping>,
    pending: Mutex<Pending>,
}

impl Log {
    fn new(history: &Path) -> Self {
        // Arm before opening so a concurrent first opt-in cannot be missed.
        let watch = history.parent().and_then(Watch::new);
        let log = Self {
            path: suffixed(history, ".efficiency"),
            mapping: OnceLock::new(),
            pending: Mutex::new(Pending { watch, retry: None }),
        };
        log.locked(false, false, |_| {});
        log
    }

    pub(super) fn current(&self) -> Option<&Layout> {
        self.mapping.get().map(Mapping::data)
    }

    pub(super) fn locked(&self, create: bool, poll: bool, op: impl FnOnce(&Layout)) -> bool {
        let mut pending = self.pending.lock().unwrap_or_else(|e| e.into_inner());
        let mapping = if let Some(mapping) = self.mapping.get() {
            if !try_lock(&mapping.file) {
                return false;
            }
            mapping
        } else {
            if poll && !pending.due() {
                return false;
            }
            // Sharing violations can end without generating a notification.
            pending.retry = Some(Instant::now() + Duration::from_secs(1));
            let file = match OpenOptions::new()
                .read(true)
                .write(true)
                .create(create)
                .share_mode(FILE_SHARE_READ_WRITE)
                .open(&self.path)
            {
                Ok(file) => file,
                Err(e) if !create && e.kind() == ErrorKind::NotFound => {
                    if pending.watch.is_some() {
                        pending.retry = None;
                    }
                    return true;
                }
                Err(_) => return false,
            };
            if !try_lock(&file) {
                return false;
            }
            // Early returns close the file and release the lock.
            let Ok(meta) = file.metadata() else {
                return false;
            };
            if meta.len() == 0 {
                if !create {
                    return true;
                }
            } else if meta.len() != SIZE as u64 {
                return false;
            }
            let Some(mapping) = Mapping::map(file) else {
                return false;
            };
            match mapping.initialize(create) {
                Err(()) => return false,
                Ok(false) => return true,
                Ok(true) => {}
            }
            pending.watch = None;
            self.mapping.get_or_init(|| mapping)
        };
        let _unlock = Unlock(&mapping.file);
        op(mapping.data());
        true
    }
}

#[no_mangle]
unsafe extern "C" fn catj_windows_log_new(ptr: *const u16, len: usize) -> *mut Log {
    crate::guard(null_mut(), || {
        let history = unsafe { path(ptr, len) };
        Box::into_raw(Box::new(Log::new(&history)))
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::daily::{Day, Sample, DAYS};

    #[test]
    fn server_and_settings_see_the_same_generation() {
        let dir = std::env::temp_dir().join(format!("catj-log-{}", std::process::id()));
        std::fs::create_dir(&dir).unwrap();
        let history = dir.join("履歴");
        let server = Log::new(&history);
        let settings = Log::new(&history);
        assert_eq!(server.epoch(), 0);
        assert!(!settings.path.exists());
        assert!(settings.enable(true));
        let sample = Sample {
            epoch: server.epoch(),
            characters: 3,
            keys: 9,
            ..Sample::default()
        };
        assert_ne!(sample.epoch, 0);
        server.record(&sample, 20261226);
        let mut days = [Day::default(); DAYS];
        let mut enabled = false;
        assert!(settings.read(&mut days, &mut enabled) && enabled);
        assert_eq!(days[0].counts[..3], [1, 3, 9]);
        assert!(settings.reset());
        server.record(&sample, 20261226);
        assert!(settings.read(&mut days, &mut enabled));
        assert_eq!(days, [Day::default(); DAYS]);
        assert!(settings.enable(false));
        assert_eq!(server.epoch(), 0);
        drop(server);
        drop(settings);
        std::fs::remove_file(suffixed(&history, ".efficiency")).unwrap();
        std::fs::remove_dir(dir).unwrap();
    }
}
