//! All TSF input-scope decisions run without allocation in both host DLLs.
//! Scope numbers are checked against the Windows SDK by input_scope.h.
const DEFAULT: i32 = 0;
const PASSWORD: i32 = 31;
const PRIVATE: i32 = 61;
const NUMERIC_PASSWORD: i32 = 63;
const NUMERIC_PIN: i32 = 64;
const ALPHANUMERIC_PIN: i32 = 65;
const ALPHANUMERIC_PIN_SET: i32 = 66;

const S_OK: i32 = 0;
const S_FALSE: i32 = 1;
const E_FAIL: i32 = 0x80004005u32 as i32;
const NONE: u8 = 0;
const UNSUPPORTED_PROPERTY: u8 = 1;
const UNAVAILABLE_VALUE: u8 = 2;

#[repr(C)]
#[derive(Default)]
struct Policy {
    non_normal: bool,
    private: bool,
    credential: bool,
    explicit_normal: bool,
    readable: bool,
    history: bool,
}

fn classify(
    scopes: &[i32],
    status: i32,
    failure: u8,
    same: bool,
    trusted: bool,
    tested_notepad: bool,
) -> Policy {
    let mut policy = Policy::default();
    for &scope in scopes {
        policy.non_normal |= scope != DEFAULT;
        policy.private |= scope == PRIVATE;
        policy.credential |= matches!(
            scope,
            PASSWORD | NUMERIC_PASSWORD | NUMERIC_PIN | ALPHANUMERIC_PIN | ALPHANUMERIC_PIN_SET
        );
    }
    // A single non-default scope wins over every ordinary scope, regardless
    // of the order supplied by the application. Unknown failures deny access.
    policy.explicit_normal = status == S_OK && !scopes.is_empty() && !policy.non_normal;
    policy.readable = trusted
        && match failure {
            NONE => status == S_OK && !policy.non_normal,
            UNSUPPORTED_PROPERTY => status == S_FALSE && scopes.is_empty(),
            UNAVAILABLE_VALUE => tested_notepad && status == E_FAIL && scopes.is_empty(),
            _ => false,
        };
    // A separate backing store must prove its own scope before any learning.
    policy.history = same && (policy.readable || (failure == NONE && policy.explicit_normal));
    policy
}

unsafe fn borrow<'a>(data: *const i32, len: usize) -> Option<&'a [i32]> {
    if len == 0 {
        return Some(&[]);
    }
    if data.is_null() || len > isize::MAX as usize / size_of::<i32>() {
        return None;
    }
    // SAFETY: the caller owns a contiguous InputScope array for this call.
    Some(unsafe { core::slice::from_raw_parts(data, len) })
}

#[no_mangle]
unsafe extern "C" fn catj_tip_classify(
    data: *const i32,
    len: usize,
    status: i32,
    failure: u8,
    same: bool,
    trusted: bool,
    tested_notepad: bool,
    out: &mut Policy,
) {
    *out = match unsafe { borrow(data, len) } {
        Some(scopes) => classify(scopes, status, failure, same, trusted, tested_notepad),
        None => Policy {
            non_normal: true,
            private: true,
            credential: true,
            ..Policy::default()
        },
    }
}

#[no_mangle]
unsafe extern "C" fn catj_tip_backing(
    data: *const i32,
    len: usize,
    request: i32,
    session: i32,
    verified: bool,
) -> bool {
    verified
        && request == S_OK
        && session == S_OK
        && unsafe { borrow(data, len) }
            .is_some_and(|scopes| scopes.iter().all(|&scope| scope == DEFAULT))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn non_normal_scopes_override_normal_even_when_mixed() {
        for value in [
            PASSWORD,
            NUMERIC_PASSWORD,
            NUMERIC_PIN,
            ALPHANUMERIC_PIN,
            ALPHANUMERIC_PIN_SET,
        ] {
            let p = classify(
                &[DEFAULT, value, PRIVATE, DEFAULT],
                S_OK,
                NONE,
                true,
                true,
                true,
            );
            assert!(p.credential && p.private && p.non_normal);
            assert!(!p.readable && !p.history && !p.explicit_normal);
        }
        let unknown = classify(&[-1], S_OK, NONE, true, true, true);
        assert!(!unknown.history && !unknown.readable);
    }

    #[test]
    fn distinguish_absent_scope_from_an_explicit_default() {
        assert!(classify(&[DEFAULT], S_OK, NONE, true, false, false).history);
        assert!(!classify(&[DEFAULT], S_OK, NONE, false, true, false).history);
        assert!(!classify(&[], S_OK, NONE, true, false, false).history);
        assert!(classify(&[], S_FALSE, UNSUPPORTED_PROPERTY, true, true, false).readable);
        assert!(!classify(&[], E_FAIL, UNAVAILABLE_VALUE, true, true, false).readable);
        assert!(classify(&[], E_FAIL, UNAVAILABLE_VALUE, true, true, true).readable);
        assert!(!classify(&[DEFAULT], S_OK, 255, true, true, true).history);
    }

    #[test]
    fn both_backing_results_and_independent_verification_are_required() {
        let scopes = [DEFAULT, PRIVATE];
        let can_record = |n, request, session, verified| unsafe {
            catj_tip_backing(scopes.as_ptr(), n, request, session, verified)
        };
        assert!(can_record(1, S_OK, S_OK, true));
        assert!(!can_record(1, S_OK, S_FALSE, true));
        assert!(!can_record(1, E_FAIL, S_OK, true));
        assert!(!can_record(1, S_OK, S_OK, false));
        assert!(!can_record(2, S_OK, S_OK, true));
    }
}
