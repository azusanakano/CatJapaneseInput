//! Linux mapping and nonblocking interprocess file lock.
use super::{guard, Layout, SeqCst, FORMAT, SIZE};
use crate::Bytes;
use std::ffi::c_void;
use std::fs::File;
use std::io::ErrorKind;
use std::os::fd::AsRawFd;
use std::os::unix::fs::{FileExt, MetadataExt};
use std::path::PathBuf;
use std::ptr::NonNull;
use std::sync::{Mutex, OnceLock};
use std::time::{Duration, Instant};

unsafe extern "C" {
    fn mmap(
        addr: *mut c_void,
        size: usize,
        prot: i32,
        flags: i32,
        fd: i32,
        offset: i64,
    ) -> *mut c_void;
    fn munmap(addr: *mut c_void, size: usize) -> i32;
}

struct Mapping {
    file: File,
    base: NonNull<Layout>,
}

// SAFETY: the mapping lives as long as the file handle, only exposes atomic
// words through shared references, and is never resized by either process.
unsafe impl Send for Mapping {}
unsafe impl Sync for Mapping {}

impl Mapping {
    fn new(file: File) -> Option<Self> {
        const READ_WRITE: i32 = 1 | 2;
        const SHARED: i32 = 1;
        let ptr = unsafe {
            mmap(
                std::ptr::null_mut(),
                SIZE,
                READ_WRITE,
                SHARED,
                file.as_raw_fd(),
                0,
            )
        };
        if ptr as isize == -1 {
            return None;
        }
        let map = Self {
            file,
            base: NonNull::new(ptr.cast())?,
        };
        (map.data().format.load(SeqCst) == FORMAT).then_some(map)
    }

    fn data(&self) -> &Layout {
        // SAFETY: mmap returns page-aligned storage of exactly SIZE bytes.
        // All bit patterns are valid for Layout's atomic integers.
        unsafe { self.base.as_ref() }
    }
}

impl Drop for Mapping {
    fn drop(&mut self) {
        unsafe { munmap(self.base.as_ptr().cast(), SIZE) };
    }
}

struct FileLock<'a>(&'a File);

impl Drop for FileLock<'_> {
    fn drop(&mut self) {
        let _ = self.0.unlock();
    }
}

pub(super) struct Log {
    path: PathBuf,
    mapping: OnceLock<Mapping>,
    access: Mutex<Option<Instant>>,
}

impl Log {
    fn new(path: PathBuf) -> Self {
        Self {
            path,
            mapping: OnceLock::new(),
            access: Mutex::new(None),
        }
    }

    pub(super) fn locked(&self, create: bool, poll: bool, op: impl FnOnce(&Layout)) -> bool {
        // File locks alone don't serialize users of the same open descriptor.
        let mut retry = self.access.lock().unwrap_or_else(|e| e.into_inner());
        if let Some(mapping) = self.mapping.get() {
            if mapping.file.try_lock().is_err() {
                return false;
            }
            let _lock = FileLock(&mapping.file);
            op(mapping.data());
            return true;
        }
        if poll {
            let now = Instant::now();
            if retry.is_some_and(|when| now < when) {
                return false;
            }
            *retry = Some(now + Duration::from_secs(1));
        }
        let file = match crate::linux::open(&self.path, true, create) {
            Ok(file) => file,
            Err(err) => return !create && err.kind() == ErrorKind::NotFound,
        };
        if file.try_lock().is_err() {
            return false;
        }
        // Until the mapping is stored, dropping the file releases its lock.
        let Ok(meta) = file.metadata() else {
            return false;
        };
        if !crate::linux::owned_file(&meta) || meta.mode() & 0o077 != 0 {
            return false;
        }
        if meta.len() == 0 {
            if !create {
                return true;
            }
            let mut init = [0u8; SIZE];
            init[..8].copy_from_slice(&FORMAT.to_le_bytes());
            if file.write_all_at(&init, 0).is_err() {
                return false;
            }
        } else if meta.len() != SIZE as u64 {
            return false;
        }
        let Some(mapping) = Mapping::new(file) else {
            return false;
        };
        let mapping = self.mapping.get_or_init(|| mapping);
        let _lock = FileLock(&mapping.file);
        op(mapping.data());
        true
    }

    pub(super) fn current(&self) -> Option<&Layout> {
        self.mapping.get().map(Mapping::data)
    }
}

#[no_mangle]
unsafe extern "C" fn catj_log_new(path: Bytes) -> *mut Log {
    guard(std::ptr::null_mut(), || {
        Box::into_raw(Box::new(Log::new(unsafe {
            crate::linux::path(path, ".efficiency")
        })))
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::daily::{Day, Sample, DAYS};
    use std::fs;

    #[test]
    fn reads_the_original_linux_daily_counter_layout() {
        use std::os::unix::fs::PermissionsExt;
        let path = crate::linux::test_path("legacy-stats");
        let mut bytes = [0; 16 + 30 * 88];
        bytes[..8].copy_from_slice(b"CATJEFF1");
        bytes[8..16].copy_from_slice(&3_u64.to_le_bytes());
        let row = [20261226_u64, 5, 13, 23, 4, 3, 2, 1, 2, 1, 0];
        for (field, value) in bytes[16..].chunks_exact_mut(8).zip(row) {
            field.copy_from_slice(&value.to_le_bytes());
        }
        fs::write(&path, bytes).unwrap();
        fs::set_permissions(&path, fs::Permissions::from_mode(0o600)).unwrap();
        let log = Log::new(path.clone());
        let mut days = [Day::default(); DAYS];
        let mut enabled = false;
        assert_eq!(log.epoch(), 3);
        assert!(log.read(&mut days, &mut enabled) && enabled);
        assert_eq!(days[0].date, row[0]);
        assert_eq!(days[0].counts, row[1..]);
        fs::remove_file(&path).unwrap();
        fs::remove_dir(path.parent().unwrap()).unwrap();
    }

    #[test]
    fn separate_mappings_share_opt_in_and_reject_expired_samples() {
        let path = crate::linux::test_path("log");
        let settings = Log::new(path.clone());
        let server = Log::new(path.clone());
        assert!(settings.reset() && !path.exists());
        assert!(settings.enable(true));
        let sample = Sample {
            epoch: server.epoch(),
            characters: 3,
            keys: 7,
            top1: true,
            ..Sample::default()
        };
        assert_ne!(sample.epoch, 0);
        for date in 1..=31 {
            server.record(&sample, date);
        }
        server.record(&sample, 1);
        server.record(&sample, 31);
        let mut days = [Day::default(); DAYS];
        let mut enabled = false;
        assert!(settings.read(&mut days, &mut enabled));
        assert!(enabled);
        assert_eq!(days[0].counts, [2, 6, 14, 0, 0, 0, 2, 0, 0, 0]);
        assert_eq!(days[29].date, 2);
        assert!(settings.reset());
        server.record(&sample, 31);
        assert!(settings.read(&mut days, &mut enabled));
        assert_eq!(days, [Day::default(); DAYS]);
        assert!(settings.enable(false));
        assert_eq!(server.epoch(), 0);
        fs::remove_file(&path).unwrap();
        fs::remove_dir(path.parent().unwrap()).unwrap();
    }

    #[test]
    fn refuses_unknown_or_public_counter_files() {
        use std::os::unix::fs::PermissionsExt;
        let path = crate::linux::test_path("unknown");
        let settings = Log::new(path.clone());
        fs::write(&path, [0; SIZE]).unwrap();
        fs::set_permissions(&path, fs::Permissions::from_mode(0o600)).unwrap();
        assert!(!settings.enable(true));
        fs::write(&path, []).unwrap();
        fs::set_permissions(&path, fs::Permissions::from_mode(0o644)).unwrap();
        assert!(!settings.enable(true));
        assert_eq!(fs::metadata(&path).unwrap().len(), 0);
        fs::remove_file(&path).unwrap();
        fs::remove_dir(path.parent().unwrap()).unwrap();
    }
}
