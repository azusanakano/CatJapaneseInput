//! UTF-16LE captures, composition joins and context previews. Keep the same
//! Unicode tables as the scorer, including the stateful grapheme rules.

use crate::{guard, normalize, slice, Bytes};
use std::ffi::c_void;

const BEFORE: usize = 3;
const AFTER: usize = 2;
const VISIBLE: usize = 2;
const LINES: usize = BEFORE + AFTER + VISIBLE;
const RETAIN: usize = 128;
const HEADING: &str = "変換に使った文脈";

extern "C" {
    fn utf8proc_grapheme_break_stateful(left: i32, right: i32, state: *mut i32) -> bool;
}

fn boundary(state: &mut i32, left: char, right: char) -> bool {
    // Both points are Unicode scalars. utf8proc updates only this caller-owned state.
    unsafe { utf8proc_grapheme_break_stateful(left as i32, right as i32, state) }
}

// If the left edge is missing, keep the first interior boundary shared by
// the ordinary scan and scans with each relevant lookbehind (GB9c, 11, 12/13).
fn confirmed_start(line: &str) -> usize {
    let mut chars = line.char_indices();
    let Some((_, mut prev)) = chars.next() else {
        return 0;
    };
    let mut states = [0; 4];
    boundary(&mut states[1], '\u{915}', '\u{94d}');
    boundary(&mut states[1], '\u{94d}', prev);
    boundary(&mut states[2], '😀', prev);
    boundary(&mut states[3], '🇦', prev);
    for (index, next) in chars {
        let mut confirmed = true;
        // Every scan must advance even if an earlier one rejected this point.
        for state in &mut states {
            confirmed &= boundary(state, prev, next);
        }
        if confirmed {
            return index;
        }
        prev = next;
    }
    line.len()
}

// Interior grapheme boundaries, indexed in both code points and bytes.
fn boundaries(line: &str) -> impl Iterator<Item = (usize, usize)> + '_ {
    let mut chars = line.char_indices().enumerate();
    let mut prev = chars.next().map_or('\0', |(_, (_, c))| c);
    let mut state = 0;
    chars.filter_map(move |(point, (byte, next))| {
        let is_boundary = boundary(&mut state, prev, next);
        prev = next;
        is_boundary.then_some((point, byte))
    })
}

fn retain(line: &str, limit: usize, suffix: bool) -> &str {
    let count = line.chars().count();
    if count <= limit {
        return line;
    }
    if suffix {
        let start = boundaries(line).find(|&(i, _)| i >= count - limit);
        &line[start.map_or(line.len(), |(_, byte)| byte)..]
    } else {
        let end = boundaries(line).take_while(|&(i, _)| i <= limit).last();
        &line[..end.map_or(0, |(_, byte)| byte)]
    }
}

fn normalize_retained(line: &str, suffix: bool) -> Option<(Vec<u8>, bool)> {
    let retained = retain(line, RETAIN, suffix);
    let mut normalized = normalize(retained.as_bytes(), false)?;
    // NFC can expand a point. Apply the same bound again before scoring.
    let kept = retain(std::str::from_utf8(&normalized).ok()?, RETAIN, suffix).len();
    let truncated = retained.len() < line.len() || kept < normalized.len();
    if suffix {
        normalized.drain(..normalized.len() - kept);
    } else {
        normalized.truncate(kept);
    }
    Some((normalized, truncated))
}

#[derive(Default)]
struct Line {
    text: Vec<u8>,
    empty: bool,
    read_truncated: bool,
    retention_truncated: bool,
}

fn prepare(units: &[u16], left: bool, right: bool, suffix: bool) -> Line {
    let mut result = Line {
        read_truncated: left || right,
        ..Line::default()
    };
    let Ok(decoded) = String::from_utf16(units) else {
        return result;
    };
    let mut line = decoded.as_str();
    if left {
        line = &line[confirmed_start(line)..];
    }
    if right {
        // The next unread point could continue the last grapheme.
        line = &line[..boundaries(line).last().map_or(0, |(_, i)| i)];
    }
    if line.is_empty() && result.read_truncated {
        return result;
    }
    if let Some((text, truncated)) = normalize_retained(line, suffix) {
        result.empty = text.is_empty() && !truncated;
        result.retention_truncated = truncated;
        result.text = text;
    }
    result
}

fn units(bytes: &[u8]) -> Vec<u16> {
    bytes
        .chunks_exact(2)
        .map(|pair| u16::from_le_bytes([pair[0], pair[1]]))
        .collect()
}

fn newline(c: &u16) -> bool {
    matches!(*c, 0xd | 0xa | 0x2028 | 0x2029)
}

fn high(c: u16) -> bool {
    matches!(c, 0xd800..=0xdbff)
}
fn low(c: u16) -> bool {
    matches!(c, 0xdc00..=0xdfff)
}

fn preceding(bytes: &[u8], clipped: bool, slots: &mut [Line]) {
    if bytes.len() % 2 != 0 {
        return;
    }
    let start = bytes.len().saturating_sub(2 * 1024);
    let clipped = clipped || start > 0;
    let acquired = units(&bytes[start..]);
    let mut remaining = acquired.as_slice();
    if clipped
        && remaining.first().is_some_and(|&c| low(c))
        && (start == 0 || high(u16::from_le_bytes([bytes[start - 2], bytes[start - 1]])))
    {
        remaining = &remaining[1..];
    }
    for slot in &mut *slots {
        slot.read_truncated = clipped;
    }
    for slot in slots.iter_mut().rev() {
        let Some(end) = remaining.iter().rposition(newline) else {
            *slot = prepare(remaining, clipped, false, true);
            break;
        };
        *slot = prepare(&remaining[end + 1..], false, false, true);
        let crlf = end > 0 && remaining[end] == 0xa && remaining[end - 1] == 0xd;
        remaining = &remaining[..end - usize::from(crlf)];
    }
}

fn following(bytes: &[u8], clipped: bool, slots: &mut [Line]) {
    if bytes.len() % 2 != 0 {
        return;
    }
    const LIMIT: usize = 512 * 2;
    let clipped = clipped || bytes.len() > LIMIT;
    let acquired = units(&bytes[..bytes.len().min(LIMIT)]);
    let mut remaining = acquired.as_slice();
    // Even a split CRLF confirms the end of the previous line.
    if clipped && remaining.last().is_some_and(|&c| high(c)) {
        remaining = &remaining[..remaining.len() - 1];
    }
    for slot in slots {
        let Some(end) = remaining.iter().position(newline) else {
            *slot = prepare(remaining, false, clipped, false);
            break;
        };
        *slot = prepare(&remaining[..end], false, false, false);
        let crlf = remaining[end..].starts_with(&[0xd, 0xa]);
        remaining = &remaining[end + 1 + usize::from(crlf)..];
    }
}

fn visible(bytes: &[u8], left: bool, right: bool) -> Line {
    if bytes.len() % 2 != 0 {
        return Line::default();
    }
    const LIMIT: usize = 256 * 2;
    let right = right || bytes.len() > LIMIT;
    let acquired = units(&bytes[..bytes.len().min(LIMIT)]);
    let mut line = acquired.as_slice();
    if line.iter().any(newline) {
        return Line::default();
    }
    if left && line.first().is_some_and(|&c| low(c)) {
        line = &line[1..];
    }
    if right && line.last().is_some_and(|&c| high(c)) {
        line = &line[..line.len() - 1];
    }
    prepare(line, left, right, false)
}

#[repr(C)]
struct Source {
    bytes: Bytes,
    left: bool,
    right: bool,
    present: bool,
}

#[repr(C)]
struct LineView {
    text: Bytes,
    has_text: bool,
    empty: bool,
    read_truncated: bool,
    retention_truncated: bool,
}

impl From<&Line> for LineView {
    fn from(line: &Line) -> Self {
        Self {
            text: line.text.as_slice().into(),
            has_text: !line.text.is_empty(),
            empty: line.empty,
            read_truncated: line.read_truncated,
            retention_truncated: line.retention_truncated,
        }
    }
}

#[repr(C)]
struct Preview {
    caret: bool,
    promoted: bool,
    from_commits: bool,
    before: bool,
    after: bool,
    replaces_before: bool,
}

fn heading(promoted: bool) -> String {
    let mut preview = HEADING.to_owned();
    if !promoted {
        preview.push_str("［順位変更なし］");
    }
    preview
}

// Text can include embedded NULs. Do not search or replace generated labels
// in captured text, even when the same words appear in the field.
unsafe fn preview(lines: &[LineView], options: Preview) -> Vec<u8> {
    const BASIC: [&str; BEFORE] = ["2行前", "1行前", "現在行"];
    const CARET: [&str; LINES] = [
        "入力位置の前（2行前）",
        "入力位置の前（1行前）",
        "入力位置の前",
        "入力位置の後",
        "入力位置の後（次の行）",
        "近くの表示文",
        "近くの表示文",
    ];
    let labels = if options.caret {
        &CARET[..]
    } else {
        &BASIC[..]
    };
    let mut out = heading(!options.caret || options.promoted).into_bytes();
    for (i, (line, label)) in lines.iter().zip(labels).enumerate() {
        if options.caret && !line.has_text && !line.empty && !line.read_truncated {
            continue;
        }
        out.extend_from_slice(b"\r\n");
        out.extend_from_slice(label.as_bytes());
        out.extend_from_slice("　".as_bytes());
        if options.caret {
            let nearest = i == BEFORE - 1;
            if options.from_commits
                && i < BEFORE
                && line.has_text
                && !(nearest && options.replaces_before)
            {
                out.extend_from_slice("［確定履歴］".as_bytes());
            }
            if (nearest && options.before) || (i == BEFORE && options.after) {
                out.extend_from_slice("［入力中の文を含む］".as_bytes());
            }
        }
        if line.read_truncated || line.retention_truncated {
            let marker = if options.caret {
                "［一部省略］"
            } else {
                "［左端省略］"
            };
            out.extend_from_slice(marker.as_bytes());
        }
        if line.has_text {
            for &byte in unsafe { line.text.as_slice() } {
                if byte == 0 {
                    out.extend_from_slice("␀".as_bytes());
                } else {
                    out.push(byte);
                }
            }
        } else {
            let marker = if line.empty {
                "［空行］"
            } else {
                "［未取得］"
            };
            out.extend_from_slice(marker.as_bytes());
        }
    }
    out
}

fn corrected_preview(old: &[u8]) -> Vec<u8> {
    let mut out = "変換に使った文脈［訂正履歴を使用］".as_bytes().to_vec();
    if old.starts_with(HEADING.as_bytes())
        && !old.starts_with("変換に使った文脈\r\n［文脈の使用なし］".as_bytes())
    {
        if let Some(i) = old.windows(2).position(|pair| pair == b"\r\n") {
            out.extend_from_slice(&old[i..]);
        }
    }
    out
}

fn append_history(out: &mut String, bytes: &[u8], limit: usize, suffix: bool) {
    let Ok(text) = std::str::from_utf8(bytes) else {
        return;
    };
    let kept = retain(text, limit, suffix);
    let truncated = kept.len() < text.len();
    if truncated && suffix {
        out.push('…');
    }
    let mut cr = false;
    for c in kept.chars() {
        match c {
            '\n' if cr => (),
            '\r' | '\n' | '\u{85}' | '\u{2028}' | '\u{2029}' => out.push('↵'),
            '\0' => out.push('␀'),
            _ => out.push(c),
        }
        cr = c == '\r';
    }
    if truncated && !suffix {
        out.push('…');
    }
}

fn history_preview<'a>(
    text: &[u8],
    matches: impl Iterator<Item = &'a [u8]>,
    promoted: bool,
) -> String {
    let mut out = heading(promoted);
    out.push_str("\r\n［入力履歴を使用］");
    if !text.is_empty() {
        out.push_str("\r\n入力履歴　");
        append_history(&mut out, text, 384, true);
        return out;
    }
    let mut shown: [&[u8]; 8] = [&[]; 8];
    let mut count = 0;
    for item in matches {
        if item.is_empty() || shown[..count].contains(&item) {
            continue;
        }
        if count == shown.len() {
            out.push_str("、…");
            break;
        }
        out.push_str(if count == 0 {
            "\r\n入力履歴と一致した候補　"
        } else {
            "、"
        });
        append_history(&mut out, item, 32, false);
        shown[count] = item;
        count += 1;
    }
    out
}

// The caller supplies borrowed inputs and copies all returned views before
// each callback returns. No wire pointer or callback is retained.
type Emit = extern "C" fn(*mut c_void, Bytes);

#[no_mangle]
unsafe extern "C" fn catj_extract_context(
    sources: *const Source,
    output: *mut c_void,
    emit: extern "C" fn(*mut c_void, *const LineView),
) {
    guard((), || unsafe {
        // Acquired left, acquired right, committed fallback, visible lines.
        let sources = slice(sources, 3 + VISIBLE);
        let mut lines: [Line; LINES] = std::array::from_fn(|_| Line::default());
        let left = if sources[0].present {
            &sources[0]
        } else {
            &sources[2]
        };
        if left.present {
            preceding(left.bytes.as_slice(), left.left, &mut lines[..BEFORE]);
        }
        let right = &sources[1];
        if right.present {
            following(
                right.bytes.as_slice(),
                right.right,
                &mut lines[BEFORE..BEFORE + AFTER],
            );
        }
        for (line, source) in lines[BEFORE + AFTER..].iter_mut().zip(&sources[3..]) {
            if source.present {
                *line = visible(source.bytes.as_slice(), source.left, source.right);
            }
        }
        let views: [LineView; LINES] = std::array::from_fn(|i| LineView::from(&lines[i]));
        emit(output, views.as_ptr());
    });
}

#[no_mangle]
unsafe extern "C" fn catj_join_context(
    text: Bytes,
    composition: Bytes,
    suffix: bool,
    output: *mut c_void,
    emit: Emit,
) -> bool {
    guard(false, || unsafe {
        if composition.len == 0 {
            return false;
        }
        let (a, b) = if suffix {
            (text, composition)
        } else {
            (composition, text)
        };
        let joined = [a.as_slice(), b.as_slice()].concat();
        let Ok(joined) = std::str::from_utf8(&joined) else {
            return false;
        };
        let Some((kept, truncated)) = normalize_retained(joined, suffix) else {
            return false;
        };
        if kept.is_empty() {
            return false;
        }
        emit(output, kept.as_slice().into());
        truncated
    })
}

#[no_mangle]
unsafe extern "C" fn catj_context_preview(
    lines: *const LineView,
    count: usize,
    options: Preview,
    output: *mut c_void,
    emit: Emit,
) {
    guard((), || unsafe {
        let out = preview(slice(lines, count), options);
        emit(output, out.as_slice().into());
    });
}

#[no_mangle]
unsafe extern "C" fn catj_correct_preview(text: Bytes, output: *mut c_void, emit: Emit) {
    guard((), || unsafe {
        let out = corrected_preview(text.as_slice());
        emit(output, out.as_slice().into());
    });
}

#[no_mangle]
unsafe extern "C" fn catj_history_preview(
    text: Bytes,
    matches: *const Bytes,
    count: usize,
    promoted: bool,
    output: *mut c_void,
    emit: Emit,
) {
    guard((), || unsafe {
        let values = slice(matches, count).iter().map(|item| item.as_slice());
        let out = history_preview(text.as_slice(), values, promoted);
        emit(output, out.as_bytes().into());
    });
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn clipped_lookbehind_requires_an_unambiguous_break() {
        for text in ["🇯🇵🇨", "\u{94d}क", "\u{200d}😀", "👩‍👩‍👧‍👦"] {
            let line = format!("{text}x");
            assert_eq!(&line[confirmed_start(&line)..], "x");
        }
    }

    #[test]
    fn history_matches_are_unique_and_capped() {
        let items = ["", "A", "A", "B", "C", "D", "E", "F", "G", "H", "H", "I"];
        let out = history_preview(&[], items.iter().map(|s| s.as_bytes()), true);
        assert!(out.ends_with("候補　A、B、C、D、E、F、G、H、…"));
    }

    #[test]
    fn clipped_right_line_break_still_confirms_the_last_grapheme() {
        for end in ["\r", "\n", "\r\n"] {
            let prefix = format!("{}\n紙{end}", "X".repeat(510 - end.len()));
            for (text, clipped) in [(prefix.clone(), true), (prefix + "\n続き", false)] {
                let bytes: Vec<_> = text.encode_utf16().flat_map(u16::to_le_bytes).collect();
                let mut lines = [Line::default(), Line::default()];
                following(&bytes, clipped, &mut lines);
                assert_eq!(lines[1].text, "紙".as_bytes());
                assert!(!lines[1].read_truncated);
            }
            let bytes: Vec<_> = format!("紙{end}")
                .encode_utf16()
                .flat_map(u16::to_le_bytes)
                .collect();
            let mut lines = [Line::default(), Line::default()];
            following(&bytes, true, &mut lines);
            assert_eq!(lines[0].text, "紙".as_bytes());
            assert!(!lines[1].empty && lines[1].text.is_empty() && lines[1].read_truncated);
        }
    }

    #[test]
    fn visible_line_breaks_are_checked_inside_the_utf16_window() {
        let utf16 = |text: &str| {
            text.encode_utf16()
                .flat_map(u16::to_le_bytes)
                .collect::<Vec<_>>()
        };
        let line = visible(&utf16(&("😀".repeat(128) + "\n次の行")), false, false);
        assert_eq!(line.text, "😀".repeat(127).as_bytes());
        assert!(line.read_truncated && !line.retention_truncated);
        for end in ["\r", "\n", "\u{2028}", "\u{2029}"] {
            let text = "猫".repeat(255) + end + "犬";
            let invalid = visible(&utf16(&text), true, true);
            assert!(invalid.text.is_empty() && !invalid.empty && !invalid.read_truncated);
        }
    }

    #[test]
    fn malformed_visible_text_does_not_create_an_empty_line() {
        for bytes in [&b"a"[..], b"\n\0", b"\0\xd8"] {
            let line = visible(bytes, false, false);
            assert!(line.text.is_empty() && !line.empty);
        }
    }
}
