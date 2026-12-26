//! Windows history on the Rust I/O worker. Keep the original file format:
//! DPAPI protects the version tag followed by one XPRESS-compressed buffer.
use super::{start_profile, Profile, Status, Storage, Warning};
use crate::windows::{path, suffixed, wide};
use std::borrow::Cow;
use std::ffi::c_void;
use std::fs::{self, OpenOptions};
use std::io::{self, ErrorKind, Read, Write};
use std::os::windows::fs::OpenOptionsExt;
use std::path::{Path, PathBuf};
use std::ptr::{null, null_mut};

const FILE_SHARE_READ: u32 = 1;
const FILE_SHARE_DELETE: u32 = 4;
const FILE_FLAG_WRITE_THROUGH: u32 = 0x80000000;
const MOVEFILE_REPLACE_EXISTING: u32 = 1;
const MOVEFILE_WRITE_THROUGH: u32 = 8;
const CRYPTPROTECT_UI_FORBIDDEN: u32 = 1;
const XPRESS: u32 = 3;
const ERROR_INVALID_DATA: i32 = 13;
const ERROR_INSUFFICIENT_BUFFER: i32 = 122;
const ERROR_BAD_COMPRESSION_BUFFER: i32 = 605;

#[repr(C)]
struct Blob {
    size: u32,
    data: *mut u8,
}

#[link(name = "crypt32")]
unsafe extern "system" {
    fn CryptProtectData(
        input: *const Blob,
        description: *const u16,
        entropy: *const Blob,
        reserved: *mut c_void,
        prompt: *mut c_void,
        flags: u32,
        result: *mut Blob,
    ) -> i32;
    fn CryptUnprotectData(
        input: *const Blob,
        description: *mut *mut u16,
        entropy: *const Blob,
        reserved: *mut c_void,
        prompt: *mut c_void,
        flags: u32,
        result: *mut Blob,
    ) -> i32;
}

#[link(name = "kernel32")]
unsafe extern "system" {
    fn LocalFree(memory: *mut c_void) -> *mut c_void;
    fn MoveFileExW(from: *const u16, to: *const u16, flags: u32) -> i32;
}

type Handle = *mut c_void;

#[link(name = "cabinet")]
unsafe extern "system" {
    fn CreateCompressor(algorithm: u32, alloc: *mut c_void, out: *mut Handle) -> i32;
    fn CreateDecompressor(algorithm: u32, alloc: *mut c_void, out: *mut Handle) -> i32;
    fn CloseCompressor(handle: Handle) -> i32;
    fn CloseDecompressor(handle: Handle) -> i32;
    fn Compress(
        handle: Handle,
        input: *const u8,
        len: usize,
        out: *mut u8,
        capacity: usize,
        size: *mut usize,
    ) -> i32;
    fn Decompress(
        handle: Handle,
        input: *const u8,
        len: usize,
        out: *mut u8,
        capacity: usize,
        size: *mut usize,
    ) -> i32;
}

// Only the returned DATA_BLOB is owned. The input remains borrowed until the
// synchronous call completes. No fallback to a machine key or to plaintext.
struct LocalBlob(Blob);

impl Drop for LocalBlob {
    fn drop(&mut self) {
        unsafe { LocalFree(self.0.data.cast()) };
    }
}

fn dpapi(data: &mut [u8], protect: bool, limit: usize) -> Result<Vec<u8>, Status> {
    let input = Blob {
        size: data.len().try_into().map_err(|_| Status::Unsupported)?,
        data: data.as_mut_ptr(),
    };
    let mut output = Blob {
        size: 0,
        data: null_mut(),
    };
    let ok = unsafe {
        if protect {
            CryptProtectData(
                &input,
                null(),
                null(),
                null_mut(),
                null_mut(),
                CRYPTPROTECT_UI_FORBIDDEN,
                &mut output,
            )
        } else {
            CryptUnprotectData(
                &input,
                null_mut(),
                null(),
                null_mut(),
                null_mut(),
                CRYPTPROTECT_UI_FORBIDDEN,
                &mut output,
            )
        }
    };
    if ok == 0 {
        return Err(match io::Error::last_os_error().raw_os_error() {
            Some(ERROR_INVALID_DATA) => Status::Corrupt,
            _ => Status::Retry,
        });
    }
    let owned = LocalBlob(output);
    let len = owned.0.size as usize;
    if len > limit || owned.0.data.is_null() {
        return Err(Status::Corrupt);
    }
    // SAFETY: DPAPI allocated len bytes, still owned until the copy finishes.
    Ok(unsafe { std::slice::from_raw_parts(owned.0.data, len) }.to_vec())
}

struct Codec(Handle, unsafe extern "system" fn(Handle) -> i32);

impl Drop for Codec {
    fn drop(&mut self) {
        unsafe { (self.1)(self.0) };
    }
}

fn compress(tag: &[u8], body: &[u8], limit: usize) -> Option<Vec<u8>> {
    let mut handle = null_mut();
    if tag.len() >= limit || unsafe { CreateCompressor(XPRESS, null_mut(), &mut handle) } == 0 {
        return None;
    }
    let codec = Codec(handle, CloseCompressor);
    let mut bytes = vec![0; limit];
    let (header, out) = bytes.split_at_mut(tag.len());
    header.copy_from_slice(tag);
    let mut size = 0;
    if unsafe {
        Compress(
            codec.0,
            body.as_ptr(),
            body.len(),
            out.as_mut_ptr(),
            out.len(),
            &mut size,
        )
    } == 0
        || size > out.len()
    {
        return None;
    }
    bytes.truncate(tag.len() + size);
    Some(bytes)
}

fn expand(input: &[u8], limit: usize) -> Result<Vec<u8>, Status> {
    let mut handle = null_mut();
    if unsafe { CreateDecompressor(XPRESS, null_mut(), &mut handle) } == 0 {
        return Err(Status::Retry);
    }
    let codec = Codec(handle, CloseDecompressor);
    let mut bytes = vec![0; limit.min(64 * 1024)];
    loop {
        let mut size = 0;
        if unsafe {
            Decompress(
                codec.0,
                input.as_ptr(),
                input.len(),
                bytes.as_mut_ptr(),
                bytes.len(),
                &mut size,
            )
        } != 0
        {
            if size > bytes.len() {
                return Err(Status::Corrupt);
            }
            bytes.truncate(size);
            return Ok(bytes);
        }
        match io::Error::last_os_error().raw_os_error() {
            Some(ERROR_INSUFFICIENT_BUFFER) if size > bytes.len() && size <= limit => {
                bytes.resize(size, 0);
            }
            Some(ERROR_INSUFFICIENT_BUFFER) => return Err(Status::Unsupported),
            Some(ERROR_BAD_COMPRESSION_BUFFER) => return Err(Status::Corrupt),
            _ => return Err(Status::Retry),
        }
    }
}

fn delete(path: &Path) -> bool {
    match fs::remove_file(path) {
        Ok(()) => true,
        Err(e) => e.kind() == ErrorKind::NotFound,
    }
}

// A deletion marker must outlive the data it invalidates.
fn delete_generation(data: &Path, marker: &Path) -> bool {
    delete(data) && delete(marker)
}

fn present(path: &Path) -> Result<bool, Status> {
    match fs::symlink_metadata(path) {
        Ok(_) => Ok(true),
        Err(e) if e.kind() == ErrorKind::NotFound => Ok(false),
        Err(_) => Err(Status::Retry),
    }
}

fn mark(path: &Path) {
    if let Ok(marker) = OpenOptions::new()
        .write(true)
        .create_new(true)
        .share_mode(FILE_SHARE_READ | FILE_SHARE_DELETE)
        .custom_flags(FILE_FLAG_WRITE_THROUGH)
        .open(path)
    {
        let _ = marker.sync_all();
    }
}

fn publish(from: &Path, to: &Path, replace: bool) -> bool {
    let flags = MOVEFILE_WRITE_THROUGH
        | if replace {
            MOVEFILE_REPLACE_EXISTING
        } else {
            0
        };
    let (from, to) = (wide(from), wide(to));
    unsafe { MoveFileExW(from.as_ptr(), to.as_ptr(), flags) != 0 }
}

struct HistoryFile {
    main: PathBuf,
    temporary: PathBuf,
    marker: PathBuf,
    pending: PathBuf,
    pending_marker: PathBuf,
}

impl HistoryFile {
    fn new(main: PathBuf) -> Self {
        Self {
            temporary: suffixed(&main, ".tmp"),
            marker: suffixed(&main, ".cleared"),
            pending: suffixed(&main, ".pending"),
            pending_marker: suffixed(&main, ".pending.cleared"),
            main,
        }
    }

    // A locked deletion marker covers the old primary, never the next
    // generation. A subsequent clear can separately invalidate that generation.
    fn recover(&self) -> Result<&Path, Status> {
        if present(&self.pending_marker)? && !delete_generation(&self.pending, &self.pending_marker)
        {
            return Err(Status::Retry);
        }
        // Keep the marker until the old file is gone. Either lock allows
        // a new write to .pending, but neither allows restoring the old file.
        if present(&self.marker)? && !delete_generation(&self.main, &self.marker) {
            return Ok(&self.pending);
        }
        // Resume an interrupted promotion without replacing another primary.
        if present(&self.pending)? && !publish(&self.pending, &self.main, false) {
            return Err(Status::Retry);
        }
        Ok(&self.main)
    }

    fn replace(&self, destination: &Path, encrypted: &[u8]) -> bool {
        if !delete(&self.temporary) {
            return false;
        }
        let Ok(mut file) = OpenOptions::new()
            .create_new(true)
            .write(true)
            .share_mode(0)
            .open(&self.temporary)
        else {
            return false;
        };
        let saved = file
            .write_all(encrypted)
            .and_then(|_| file.sync_all())
            .is_ok();
        drop(file);
        if saved && publish(&self.temporary, destination, true) {
            return true;
        }
        delete(&self.temporary);
        false
    }
}

impl Storage for HistoryFile {
    fn read(&self, limit: usize) -> Result<Vec<u8>, Status> {
        delete(&self.temporary);
        if self.recover()? != self.main {
            return Err(Status::Retry);
        }
        let mut file = OpenOptions::new()
            .read(true)
            .share_mode(FILE_SHARE_READ | FILE_SHARE_DELETE)
            .open(&self.main)
            .map_err(|err| match err.kind() {
                ErrorKind::NotFound => Status::Missing,
                _ => Status::Retry,
            })?;
        let size = file.metadata().map_err(|_| Status::Retry)?.len();
        if size == 0 {
            return Err(Status::Corrupt);
        }
        if size > limit as u64 {
            return Err(Status::Unsupported);
        }
        let mut encrypted = vec![0; size as usize];
        file.read_exact(&mut encrypted).map_err(|_| Status::Retry)?;
        dpapi(&mut encrypted, false, limit)
    }

    fn expand<'a>(&self, input: &'a [u8], capacity: usize) -> Result<Cow<'a, [u8]>, Status> {
        expand(input, capacity).map(Cow::Owned)
    }

    fn write(&self, tag: &[u8], body: &[u8], limit: usize) -> bool {
        let Some(mut compressed) = compress(tag, body, limit) else {
            return false;
        };
        let Ok(encrypted) = dpapi(&mut compressed, true, limit) else {
            return false;
        };
        self.recover()
            .is_ok_and(|path| self.replace(path, &encrypted))
    }

    fn clear(&self) -> bool {
        // Leave a marker for the next process if deletion is interrupted.
        if present(&self.pending) != Ok(false) {
            mark(&self.pending_marker);
        }
        mark(&self.marker);
        let main = delete(&self.main);
        let pending = delete_generation(&self.pending, &self.pending_marker);
        delete(&self.temporary) && main && pending && delete(&self.marker)
    }
}

#[no_mangle]
unsafe extern "C" fn catj_windows_history_new(
    ptr: *const u16,
    len: usize,
    words: bool,
    warn: extern "C" fn(Warning),
) -> *mut Profile {
    crate::guard(null_mut(), || {
        let path = unsafe { path(ptr, len) };
        let file = HistoryFile::new(if words {
            suffixed(&path, ".words")
        } else {
            path
        });
        start_profile(file, words, warn)
    })
}

#[cfg(test)]
mod tests {
    use super::super::{Contents, MAX_FILE};
    use super::*;

    #[test]
    fn tagged_xpress_round_trip_checks_bounds() {
        let original = vec![b'a'; 128 * 1024];
        let data = compress(b"tag", &original, original.len()).unwrap();
        assert_eq!(&data[..3], b"tag");
        assert_eq!(
            expand(&data[3..], original.len() - 1),
            Err(Status::Unsupported)
        );
        assert_eq!(expand(&data[3..], original.len()).unwrap(), original);
    }

    #[test]
    fn shutdown_keeps_the_next_generation_while_the_old_primary_is_locked() {
        use super::super::{catj_history_append, catj_history_clear, catj_history_drop};
        extern "C" fn ignore(_: Warning) {}

        let dir = std::env::temp_dir().join(format!("catj-primary-{}", std::process::id()));
        fs::create_dir(&dir).unwrap();
        let file = HistoryFile::new(dir.join("履歴.bin"));
        let mut old = Contents::default();
        old.append("消去前", false);
        assert!(file.save(&old, false));
        let busy = OpenOptions::new()
            .read(true)
            .share_mode(FILE_SHARE_READ)
            .open(&file.main)
            .unwrap();
        let worker = start_profile(HistoryFile::new(file.main.clone()), false, ignore);
        assert!(!worker.is_null());
        // SAFETY: this thread owns the handle until drop joins the worker.
        unsafe {
            assert!(!catj_history_clear(&*worker));
            assert!(catj_history_append(
                &*worker,
                "消去後".as_bytes().into(),
                true,
                false,
                0
            ));
            catj_history_drop(worker);
        }
        let staged = file.pending.exists() && file.marker.exists() && file.main.exists();
        drop(busy);
        let restored = file.restore(false).map(|contents| contents.text);
        assert!(file.clear());
        fs::remove_dir(dir).unwrap();
        assert_eq!(restored, Ok(String::from("消去後")));
        assert!(staged);
    }

    #[test]
    fn locked_clear_does_not_erase_newer_encrypted_history() {
        let root = std::env::temp_dir().join(format!("catj-history-{}", std::process::id()));
        fs::create_dir(&root).unwrap();
        let file = HistoryFile::new(root.join("テスト.bin"));
        let mut input = Contents::default();
        input.append("日本語", false);
        assert!(file.save(&input, false));
        assert_eq!(file.restore(false).unwrap().text, input.text);
        let raw = fs::read(&file.main).unwrap();
        assert!(!raw
            .windows(input.text.len())
            .any(|s| s == input.text.as_bytes()));
        mark(&file.marker);
        let busy = OpenOptions::new()
            .read(true)
            .share_mode(FILE_SHARE_READ)
            .open(&file.marker)
            .unwrap();
        assert!(!file.clear());
        input.text = "次の入力".to_string();
        assert!(file.save(&input, false));
        assert!(file.pending.exists());
        assert_eq!(file.read(MAX_FILE), Err(Status::Retry));
        drop(busy);
        assert_eq!(file.restore(false).unwrap().text, input.text);
        assert!(!file.pending.exists());
        assert!(file.clear());
        fs::remove_dir(root).unwrap();
    }
}
