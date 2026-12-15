//! Server-side CatJapaneseInput logic. See catj_rust.h for the borrowed C ABI.
//! The caller owns all input arrays for the duration of a call. Views returned
//! through callbacks are borrowed only until the callback returns.

mod correction;
mod model;
mod tracker;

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
        impl $view {
            unsafe fn to_owned_data(&self) -> $name {
                $name { $( $field: unsafe { self.$field.as_slice() }.to_vec() ),+ }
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

// Use the very same Unicode 17 tables and kana folding as the model. The
// caller bounds each field before normalization. A decomposed anchor can grow.
fn normalize(text: &[u8], reading: bool) -> Option<Vec<u8>> {
    if text.is_ascii() {
        return Some(text.to_vec());
    }
    #[cfg(not(test))]
    {
        extern "C" {
            fn catj_normalize(
                input: Bytes,
                reading: bool,
                output: *mut u8,
                capacity: usize,
            ) -> usize;
        }
        let mut output = Vec::with_capacity(text.len());
        loop {
            let n = unsafe {
                catj_normalize(text.into(), reading, output.as_mut_ptr(), output.capacity())
            };
            if n == usize::MAX {
                return None;
            }
            if n <= output.capacity() {
                // The C++ shim filled the first n bytes on success.
                unsafe { output.set_len(n) };
                return Some(output);
            }
            output.reserve_exact(n);
        }
    }
    #[cfg(test)]
    {
        let _ = reading;
        panic!("Unicode normalization requires the linked native tests")
    }
}
