//! Server-side CatJapaneseInput logic. See catj_rust.h for the borrowed C ABI.
//! The caller owns all input arrays for the duration of a call. Views returned
//! through callbacks are borrowed only until the callback returns. The tracker
//! keeps queue indices and flags. Its payloads stay in the originating session.

mod context;
mod correction;
mod history;
mod model;
mod rerank;
mod scoring;
mod segments;
mod tracker;
mod unicode;
mod visible;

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

// Keep each owned record and its flat FFI view in the same field order.
macro_rules! record {
    ($name:ident, $view:ident, $($field:ident),+) => {
        #[derive(Clone, Debug, Default, PartialEq, Eq)]
        struct $name { $( $field: Vec<u8> ),+ }

        #[derive(Clone, Copy)]
        #[repr(C)]
        struct $view { $( $field: Bytes ),+ }

        impl From<&$name> for $view {
            fn from(value: &$name) -> Self {
                Self { $( $field: value.$field.as_slice().into() ),+ }
            }
        }
    };
}

record!(Segment, SegmentView, reading, value);

impl SegmentView {
    unsafe fn to_owned_data(&self) -> Segment {
        Segment {
            reading: unsafe { self.reading.as_slice() }.to_vec(),
            value: unsafe { self.value.as_slice() }.to_vec(),
        }
    }
}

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
