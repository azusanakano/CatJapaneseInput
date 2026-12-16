//! Decide whether a history is eligible before reading its contents.
//! Keep time budgets and recurrence weights identical to the Mozc adapter.
use crate::{guard, Bytes};
use std::ffi::c_void;

const MAX_HISTORY: usize = 32 * 1024;

#[derive(Default)]
#[repr(C)]
struct HistoryRequest {
    original_size: usize,
    has_document: bool,
    prediction: bool,
    preview: bool,
    single_segment: bool,
    has_alternatives: bool,
    use_history: bool,
    context_enabled: bool,
    learning_enabled: bool,
}

#[no_mangle]
extern "C" fn catj_use_history(r: &HistoryRequest) -> bool {
    r.use_history
        && r.context_enabled
        && r.learning_enabled
        && !r.has_document
        && r.original_size <= MAX_HISTORY
        && !(r.prediction && !r.preview && r.single_segment && !r.has_alternatives)
}

#[no_mangle]
extern "C" fn catj_budget_micros(original_size: usize) -> i64 {
    // Use the size before NFC, even when NFC makes the string shorter.
    2000 + (6000 * original_size.min(MAX_HISTORY) / MAX_HISTORY) as i64
}

#[no_mangle]
unsafe extern "C" fn catj_recurrence(
    history: Bytes,
    surface: Bytes,
    score: f64,
    prepared: bool,
    matched: &mut bool,
) -> f64 {
    *matched = false;
    guard(f64::NAN, || {
        let text = history.as_slice();
        let term = surface.as_slice();
        // Match exact NFC surfaces, including embedded zeroes.
        let (Ok(text), Ok(term)) = (std::str::from_utf8(text), std::str::from_utf8(term)) else {
            return f64::NAN;
        };
        *matched = text.contains(term);
        if !*matched {
            score
        } else if prepared {
            score + 0.25
        } else {
            score + 1.0
        }
    })
}

#[no_mangle]
extern "C" fn catj_unused_preview(
    reason: u8,
    output: *mut c_void,
    emit: extern "C" fn(*mut c_void, Bytes),
) {
    let message = match reason {
        1 => "対応するモデルを読み込めませんでした",
        2 => "処理時間内に採点できませんでした",
        3 => "採点に使える文章がありません",
        4 => "比較できる候補がありません",
        _ => "文章を取得できませんでした",
    };
    for part in ["変換に使った文脈\r\n［文脈の使用なし］", message] {
        emit(output, part.as_bytes().into());
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn history_requires_permission_and_no_document_text() {
        let mut r = HistoryRequest {
            original_size: MAX_HISTORY,
            use_history: true,
            context_enabled: true,
            learning_enabled: true,
            ..HistoryRequest::default()
        };
        assert!(catj_use_history(&r));
        r.prediction = true;
        r.single_segment = true;
        assert!(!catj_use_history(&r));
        r.preview = true;
        assert!(catj_use_history(&r));
        r.has_document = true;
        assert!(!catj_use_history(&r));
        r.has_document = false;
        r.learning_enabled = false;
        assert!(!catj_use_history(&r));
        r.learning_enabled = true;
        r.original_size += 1;
        assert!(!catj_use_history(&r));
        assert_eq!(catj_budget_micros(0), 2000);
        assert_eq!(catj_budget_micros(8192), 3500);
        assert_eq!(catj_budget_micros(MAX_HISTORY), 8000);
    }
    #[test]
    fn recurrence_uses_exact_surface() {
        let mut found = false;
        let text = "白い紙\0に書く".as_bytes().into();
        for (term, prepared, expected) in
            [("紙", true, 0.75), ("紙\0", false, 1.5), ("神", true, 0.5)]
        {
            let score =
                unsafe { catj_recurrence(text, term.as_bytes().into(), 0.5, prepared, &mut found) };
            assert_eq!(score, expected);
            assert_eq!(found, term != "神");
        }
    }
}
