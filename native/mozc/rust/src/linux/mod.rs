//! Linux desktop back end. The Mozc client and server link the same staticlib.
mod ibus;

use crate::Bytes;
use std::ffi::OsStr;
use std::fs::{File, OpenOptions};
use std::os::unix::ffi::OsStrExt;
use std::os::unix::fs::{MetadataExt, OpenOptionsExt};
use std::path::{Path, PathBuf};

// Linux O_NONBLOCK | O_NOFOLLOW. Never block on a FIFO or follow a link
// while opening a profile. Rust's standard library also sets O_CLOEXEC.
const FILE_FLAGS: i32 = 0o4000 | 0o400000;

unsafe extern "C" {
    fn geteuid() -> u32;
}

pub(crate) unsafe fn path(bytes: Bytes, suffix: &str) -> PathBuf {
    let mut name = OsStr::from_bytes(unsafe { bytes.as_slice() }).to_owned();
    name.push(suffix);
    PathBuf::from(name)
}

pub(crate) fn open(path: &Path, writable: bool, create: bool) -> std::io::Result<File> {
    OpenOptions::new()
        .read(true)
        .write(writable)
        .create(create)
        .mode(0o600)
        .custom_flags(FILE_FLAGS)
        .open(path)
}

pub(crate) fn owned_file(meta: &std::fs::Metadata) -> bool {
    meta.is_file() && meta.nlink() == 1 && meta.uid() == unsafe { geteuid() }
}

#[cfg(test)]
pub(crate) fn test_path(label: &str) -> PathBuf {
    let dir = std::env::temp_dir().join(format!("catj-{label}-{}", std::process::id()));
    std::fs::create_dir(&dir).unwrap();
    dir.join("profile")
}
