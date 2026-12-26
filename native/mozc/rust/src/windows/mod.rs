//! Paths passed by the Windows host are UTF-16 code units. Preserve their
//! original representation, including non-Unicode Windows file names.
use std::ffi::OsString;
use std::os::windows::ffi::{OsStrExt, OsStringExt};
use std::path::{Path, PathBuf};

pub(crate) unsafe fn path(ptr: *const u16, count: usize) -> PathBuf {
    let units = unsafe { crate::slice(ptr, count) };
    assert!(!units.is_empty() && !units.contains(&0));
    PathBuf::from(OsString::from_wide(units))
}

pub(crate) fn suffixed(path: &Path, suffix: &str) -> PathBuf {
    let mut name = path.as_os_str().to_owned();
    name.push(suffix);
    PathBuf::from(name)
}

pub(crate) fn wide(path: &Path) -> Vec<u16> {
    path.as_os_str().encode_wide().chain([0]).collect()
}
