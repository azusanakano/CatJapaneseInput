//! Shared CatJapaneseInput logic. See catj_rust.h for the borrowed C ABI.
//! The caller owns all input arrays for the duration of a call. Views returned
//! through callbacks are borrowed only until the callback returns. The tracker
//! keeps queue indices and flags. Its payloads stay in the originating session.

mod context;
mod correction;
#[cfg(any(windows, all(target_os = "linux", feature = "linux-ibus")))]
mod daily;
mod efficiency;
// The portable scoring probe has no desktop storage provider.
#[cfg_attr(
    not(any(windows, all(target_os = "linux", feature = "linux-ibus"))),
    allow(dead_code)
)]
mod history;
#[cfg(all(target_os = "linux", feature = "linux-ibus"))]
mod linux;
mod model;
mod rerank;
mod scoring;
mod segments;
mod tracker;
mod unicode;
mod visible;
#[cfg(windows)]
mod windows;
mod words;

use unicode::normalize;

use std::panic::{catch_unwind, AssertUnwindSafe};

// Never unwind through C++. Failed computations must not promote a candidate
// or invent a confirmed commit. Only the wrapper handles raw pointers.
fn guard<T>(fallback: T, f: impl FnOnce() -> T) -> T {
    catch_unwind(AssertUnwindSafe(f)).unwrap_or(fallback)
}

/// A nonempty array must be aligned, initialized and live for the entire borrow.
/// Empty std::vector and string_view values can have a null data pointer.
unsafe fn slice<'a, T>(data: *const T, len: usize) -> &'a [T] {
    if len == 0 {
        &[]
    } else {
        assert!(!data.is_null() && len <= isize::MAX as usize / std::mem::size_of::<T>());
        unsafe { std::slice::from_raw_parts(data, len) }
    }
}

#[repr(C)]
#[derive(Clone, Copy)]
struct Bytes {
    data: *const u8,
    len: usize,
}

impl Bytes {
    unsafe fn as_slice(&self) -> &[u8] {
        unsafe { slice(self.data, self.len) }
    }
}

impl From<&[u8]> for Bytes {
    fn from(value: &[u8]) -> Self {
        Self {
            data: value.as_ptr(),
            len: value.len(),
        }
    }
}

// Use the same fields for owned bytes, borrowed slices and flat C ABI views.
macro_rules! record {
    ($name:ident, $view:ident, $($field:ident),+) => {
        #[derive(Clone, Debug, Default, PartialEq, Eq)]
        struct $name<T = Vec<u8>> { $( $field: T ),+ }

        impl<'a> From<&'a $name> for $name<&'a [u8]> {
            fn from(value: &'a $name) -> Self {
                Self { $( $field: value.$field.as_slice() ),+ }
            }
        }

        #[derive(Clone, Copy)]
        #[repr(C)]
        struct $view { $( $field: Bytes ),+ }

        impl $view {
            // The caller keeps every nonempty field live for this borrow.
            unsafe fn borrowed(&self) -> $name<&[u8]> {
                $name { $( $field: unsafe { self.$field.as_slice() } ),+ }
            }
        }

        impl From<&$name> for $view {
            fn from(value: &$name) -> Self {
                Self { $( $field: value.$field.as_slice().into() ),+ }
            }
        }
    };
}

record!(Segment, SegmentView, reading, value);

record!(
    Correction,
    CorrectionView,
    reading,
    rejected,
    accepted,
    preceding_reading,
    following_reading,
    original_head
);
