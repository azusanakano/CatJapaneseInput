//! A profile's bounded kana trie. Small subtrees are buckets, so long
//! unique suffixes cost no nodes. Only the modified path is copied while
//! the persistence worker holds a snapshot. No disk access on the key path.
use std::collections::BTreeMap;
use std::sync::Arc;

pub(crate) const LIMIT: usize = 100_000;
const PICKS: usize = 8;
const LINKS: usize = 3;
const FIELD: usize = 96;
const PREVIOUS: usize = 48;
pub(crate) const MAX_BYTES: usize = 4 + LIMIT * (15 + 2 * FIELD + LINKS * (5 + PREVIOUS));

fn reading(s: &str) -> bool {
    (1..=FIELD).contains(&s.len()) && s.chars().all(|c| matches!(c, 'ぁ'..='ゖ' | 'ー'))
}

fn surface(s: &str) -> bool {
    (1..=FIELD).contains(&s.len())
        && s.chars().all(|c| {
            matches!(c, 'ぁ'..='ゖ' | 'ァ'..='ヺ' | 'ー' | '々' | '〇'
            | '㐀'..='䶿' | '一'..='鿿' | '\u{20000}'..='\u{2fa1f}')
        })
}

#[derive(Clone)]
pub(crate) struct Word {
    pub reading: Box<str>,
    pub value: Box<str>,
    pub hits: u32,
    last: u64,
    // Oldest to newest, local to this target. No document text.
    links: Vec<(Box<str>, u32)>,
}

impl Word {
    pub fn paired(&self, previous: &str) -> u32 {
        self.links
            .iter()
            .find(|(p, _)| &**p == previous)
            .map_or(0, |p| p.1)
    }

    fn link(&mut self, key: &str, n: u32) {
        if key.len() > PREVIOUS || !surface(key) {
            return;
        }
        let count = if let Some(i) = self.links.iter().position(|p| &*p.0 == key) {
            self.links.remove(i).1.saturating_add(n)
        } else {
            n
        };
        if self.links.len() == LINKS {
            self.links.remove(0);
        }
        self.links.push((key.into(), count));
    }

    fn rank(&self) -> (u32, std::cmp::Reverse<usize>, u64) {
        // Kana occupy three bytes each. Among equally familiar completions
        // prefer the one needing fewer extra kana, then the newest use.
        (self.hits, std::cmp::Reverse(self.reading.len()), self.last)
    }
}

#[derive(Default, Clone)]
struct Node {
    here: Vec<Arc<Word>>,
    children: BTreeMap<char, Arc<Node>>,
    best: Vec<Arc<Word>>,
    oldest: u64,
}

impl Node {
    fn locate(&self, rest: &str) -> Option<&Self> {
        if self.children.is_empty() || rest.is_empty() {
            return Some(self);
        }
        let mut chars = rest.chars();
        self.children.get(&chars.next()?)?.locate(chars.as_str())
    }

    fn update_oldest(&mut self) {
        self.oldest = self
            .here
            .iter()
            .map(|w| w.last)
            .chain(self.children.values().map(|n| n.oldest))
            .min()
            .unwrap_or(0);
    }

    fn refresh(&mut self) {
        self.best.clear();
        if !self.children.is_empty() {
            self.best.extend(self.here.iter().cloned());
            for child in self.children.values() {
                self.best.extend(child.shortlist().iter().cloned());
            }
            self.best
                .sort_unstable_by_key(|w| std::cmp::Reverse(w.rank()));
            self.best.truncate(PICKS);
        }
        self.update_oldest();
    }

    fn shortlist(&self) -> &[Arc<Word>] {
        if self.children.is_empty() {
            &self.here
        } else {
            &self.best
        }
    }

    // An overflowing bucket contains exactly PICKS + 1 records. If all of
    // them have one reading, the eviction can happen several levels below.
    fn split_bucket(&mut self, offset: usize) -> bool {
        let mut grew = true;
        for word in std::mem::take(&mut self.here) {
            if word.reading.len() == offset {
                self.here.push(word);
            } else {
                grew &= self.descend(word, offset);
            }
        }
        if self.here.len() > PICKS {
            let (oldest, _) = self
                .here
                .iter()
                .enumerate()
                .min_by_key(|(_, w)| w.last)
                .unwrap();
            self.here.swap_remove(oldest);
            grew = false;
        }
        self.refresh();
        grew
    }

    // The caller removes a previous copy before replacing a record.
    // Return true only if the subtree gained a record.
    fn put(&mut self, word: Arc<Word>, offset: usize) -> bool {
        let mut added = true;
        if word.reading.len() == offset || self.children.is_empty() {
            self.here.push(word.clone());
            if self.here.len() > PICKS {
                return self.split_bucket(offset);
            }
        } else {
            added = self.descend(word.clone(), offset);
        }
        if !added {
            self.refresh();
        } else {
            if !self.children.is_empty() {
                self.best.push(word.clone());
                self.best
                    .sort_unstable_by_key(|w| std::cmp::Reverse(w.rank()));
                self.best.truncate(PICKS);
            }
            if self.oldest == 0 || word.last < self.oldest {
                self.oldest = word.last;
            }
        }
        added
    }

    fn descend(&mut self, w: Arc<Word>, offset: usize) -> bool {
        let c = w.reading[offset..].chars().next().unwrap();
        Arc::make_mut(self.children.entry(c).or_default()).put(w, offset + c.len_utf8())
    }

    fn pop(&mut self, id: u64, rest: Option<&str>) -> Option<Arc<Word>> {
        let old = if let Some(i) = self.here.iter().position(|w| w.last == id) {
            self.here.swap_remove(i)
        } else {
            let (key, next) = if let Some(r) = rest {
                let mut chars = r.chars();
                (chars.next()?, Some(chars.as_str()))
            } else {
                (*self.children.iter().find(|(_, n)| n.oldest == id)?.0, None)
            };
            let child = self.children.get_mut(&key)?;
            let removed = Arc::make_mut(child).pop(id, next)?;
            if child.oldest == 0 {
                self.children.remove(&key);
            }
            removed
        };
        self.refresh();
        Some(old)
    }

    fn collect<'a>(&'a self, out: &mut Vec<&'a Word>) {
        out.extend(self.here.iter().map(AsRef::as_ref));
        for child in self.children.values() {
            child.collect(out);
        }
    }
}

#[derive(Default, Clone)]
pub(crate) struct Memory {
    root: Arc<Node>,
    len: usize,
    clock: u64,
}

impl Memory {
    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    pub fn lookup(&self, query: &str, previous: &str) -> Vec<&Word> {
        if !reading(query) {
            return vec![];
        }
        let Some(node) = self.root.locate(query) else {
            return vec![];
        };
        let mut choices: Vec<&Word> = node
            .shortlist()
            .iter()
            .map(AsRef::as_ref)
            .filter(|w: &&Word| w.reading.starts_with(query))
            .collect();
        choices.sort_unstable_by_key(|w| {
            std::cmp::Reverse((w.paired(previous), &*w.reading == query, w.rank()))
        });
        choices
    }

    fn take(&mut self, key: &str, value: &str) -> Option<Word> {
        let id = self
            .root
            .locate(key)?
            .here
            .iter()
            .find(|w| &*w.reading == key && &*w.value == value)?
            .last;
        let old = Arc::make_mut(&mut self.root).pop(id, Some(key))?;
        self.len -= 1;
        Some(Arc::unwrap_or_clone(old))
    }

    pub fn remove(&mut self, key: &str, value: &str) -> bool {
        self.take(key, value).is_some()
    }

    fn insert(&mut self, mut word: Word) {
        self.clock += 1;
        word.last = self.clock;
        let root = Arc::make_mut(&mut self.root);
        if !root.put(Arc::new(word), 0) {
            return;
        }
        if self.len == LIMIT {
            root.pop(root.oldest, None).expect("nonempty trie");
        } else {
            self.len += 1;
        }
    }

    pub fn learn(&mut self, key: &str, value: &str, previous: &str) -> bool {
        if !reading(key) || !surface(value) {
            return false;
        }
        let mut word = self.take(key, value).unwrap_or_else(|| Word {
            reading: key.into(),
            value: value.into(),
            hits: 0,
            last: 0,
            links: Vec::new(),
        });
        word.hits = word.hits.saturating_add(1);
        word.link(previous, 1);
        self.insert(word);
        true
    }

    fn chronological(&self) -> Vec<&Word> {
        let mut words = Vec::with_capacity(self.len);
        self.root.collect(&mut words);
        words.sort_unstable_by_key(|w| w.last);
        words
    }

    pub fn merge(&mut self, newer: Self) {
        for entry in newer.chronological() {
            if let Some(mut old) = self.take(&entry.reading, &entry.value) {
                old.hits = old.hits.saturating_add(entry.hits);
                for (key, hits) in &entry.links {
                    old.link(key, *hits);
                }
                self.insert(old);
            } else {
                self.insert(entry.clone());
            }
        }
    }

    pub fn encode(&self) -> Vec<u8> {
        fn field(buf: &mut Vec<u8>, s: &str) {
            buf.push(s.len() as u8);
            buf.extend(s.as_bytes());
        }
        let words = self.chronological();
        debug_assert_eq!(words.len(), self.len);
        let mut out = Vec::with_capacity(words.len() * 40 + 4);
        out.extend((words.len() as u32).to_le_bytes());
        for w in words {
            field(&mut out, &w.reading);
            field(&mut out, &w.value);
            out.extend(w.hits.to_le_bytes());
            out.push(w.links.len() as u8);
            for (p, n) in &w.links {
                field(&mut out, p);
                out.extend(n.to_le_bytes());
            }
        }
        out
    }

    pub fn decode(mut bytes: &[u8]) -> Option<Self> {
        fn number(input: &mut &[u8]) -> Option<u32> {
            Some(u32::from_le_bytes(input.split_off(..4)?.try_into().ok()?))
        }
        fn field<'a>(input: &mut &'a [u8]) -> Option<&'a str> {
            let size = *input.split_off_first()? as usize;
            std::str::from_utf8(input.split_off(..size)?).ok()
        }
        let count = number(&mut bytes)? as usize;
        if count > LIMIT {
            return None;
        }
        let mut result = Self::default();
        for _ in 0..count {
            let key = field(&mut bytes)?;
            let value = field(&mut bytes)?;
            let hits = number(&mut bytes)?;
            let pairs = *bytes.split_off_first()? as usize;
            if hits == 0
                || !reading(key)
                || !surface(value)
                || pairs > LINKS
                || result.remove(key, value)
            {
                return None;
            }
            let mut w = Word {
                reading: key.into(),
                value: value.into(),
                hits,
                last: 0,
                links: Vec::new(),
            };
            for _ in 0..pairs {
                let p = field(&mut bytes)?;
                let n = number(&mut bytes)?;
                if n == 0 || n > hits || p.len() > PREVIOUS || !surface(p) || w.paired(p) != 0 {
                    return None;
                }
                w.link(p, n);
            }
            result.insert(w);
        }
        (bytes.is_empty() && result.len == count).then_some(result)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn words(memory: &Memory, query: &str, previous: &str) -> Vec<String> {
        memory
            .lookup(query, previous)
            .iter()
            .map(|w| w.value.to_string())
            .collect()
    }

    #[test]
    fn equal_frequency_prefers_the_closest_completion_unless_a_pair_wins() {
        let mut m = Memory::default();
        m.learn("かいぎ", "会議", "明日");
        m.learn("かいじょう", "会場", "受付");
        assert_eq!(words(&m, "かい", ""), ["会議", "会場"]);
        assert_eq!(words(&m, "かい", "受付"), ["会場", "会議"]);
        m.learn("かいじょう", "会場", "");
        assert_eq!(words(&m, "かい", "")[0], "会場");
    }

    #[test]
    fn ninth_spelling_survives_bucket_splits_and_restart() {
        let mut m = Memory::default();
        m.learn("ねこ", "猫", "");
        for c in "紙神髪上加見噛守嘉".chars() {
            assert!(m.learn("かみ", &c.to_string(), "前"));
        }
        let expected = ["嘉", "守", "噛", "見", "加", "上", "髪", "神"];
        assert_eq!(words(&m, "か", "前"), expected);
        let saved = m.encode();
        let restored = Memory::decode(&saved).expect("the count must match the stored words");
        assert_eq!(restored.len, PICKS + 1);
        assert_eq!(words(&restored, "かみ", "前"), expected);
        assert_eq!(words(&restored, "ね", ""), ["猫"]);
        assert_eq!(restored.encode(), saved);
    }

    #[test]
    fn capacity_evicts_an_old_word_without_leaving_stale_prefixes() {
        let mut m = Memory::default();
        let key =
            |n: usize| {
                std::iter::once('に')
                    .chain((0..4).map(|k| {
                        char::from_u32('あ' as u32 + ((n >> (5 * k)) & 31) as u32).unwrap()
                    }))
                    .collect::<String>()
            };
        for n in 0..LIMIT {
            let s = key(n);
            m.learn(&s, &s, "");
        }
        m.learn(&key(0), &key(0), "");
        m.learn("おまけ", "追加", "");
        assert_eq!(m.len, LIMIT);
        assert!(m.lookup(&key(1), "").is_empty());
        assert_eq!(m.lookup(&key(0), "")[0].hits, 2);
        assert_eq!(words(&m, "おま", ""), ["追加"]);
        let payload = m.encode();
        assert!(payload.len() <= MAX_BYTES);
        let restored = Memory::decode(&payload).unwrap();
        assert_eq!(restored.len, LIMIT);
        assert_eq!(restored.lookup("に", "")[0].reading.as_ref(), key(0));

        // Replacing a spelling at the per-reading limit needs no global eviction.
        for c in "紙神髪上加見噛守".chars() {
            m.learn("かみ", &c.to_string(), "");
        }
        let oldest = m.root.oldest;
        m.learn("かみ", "嘉", "");
        assert_eq!(m.len, LIMIT);
        assert_eq!(m.root.oldest, oldest);
        assert_eq!(words(&m, "かみ", "").len(), PICKS);
    }

    #[test]
    fn remembers_prefixes_and_predecessors_after_restart() {
        let mut m = Memory::default();
        m.learn("せんたく", "洗濯", "シャツ");
        for _ in 0..3 {
            m.learn("せんたく", "選択", "項目");
        }
        m.learn("せんたくき", "洗濯機", "");
        assert_eq!(words(&m, "せんた", "")[0], "選択");
        assert_eq!(words(&m, "せんたく", "シャツ")[0], "洗濯");
        assert_eq!(words(&m, "せんた", "項目")[0], "選択");
        let saved = m.encode();
        let restored = Memory::decode(&saved).unwrap();
        assert_eq!(
            words(&restored, "せんた", "シャツ"),
            ["洗濯", "選択", "洗濯機"]
        );
        assert_eq!(words(&restored, "せんたくき", ""), ["洗濯機"]);
        assert_eq!(restored.len, 3);
        assert!(words(&restored, "せんたくもの", "").is_empty());
        assert!(Memory::decode(&saved[..saved.len() - 1]).is_none());
        assert!(Memory::decode(&[255; 12]).is_none());
    }

    #[test]
    fn rejects_unusable_words_and_ignores_partial_readings() {
        let mut m = Memory::default();
        for (r, v) in [
            ("", "犬"),
            ("あい", ""),
            ("あい", "a@example.com"),
            ("abc", "犬"),
            ("かな", "１２３４"),
            ("かな", "改\n行"),
            ("よみ", "1234"),
        ] {
            m.learn(r, v, "");
        }
        assert_eq!(m.len, 0);
        m.learn("きょう", "きょう", "");
        assert!(words(&m, "", "").is_empty());
        assert!(words(&m, "きょu", "").is_empty());
        assert_eq!(words(&m, "きょ", ""), ["きょう"]);
    }

    #[test]
    fn split_branches_keep_the_best_eight_and_allow_deeper_matches() {
        let mut m = Memory::default();
        for c in "あいうえおかきくけこさし".chars() {
            let k = format!("かな{c}");
            m.learn(&k, &k, "");
        }
        assert_eq!(words(&m, "かな", "").len(), 8);
        assert_eq!(words(&m, "かなあ", ""), ["かなあ"]);
        let snapshot = m.clone();
        m.learn("かなあ", "かなあ", "");
        assert_eq!(words(&m, "かな", "")[0], "かなあ");
        assert_eq!(words(&snapshot, "かな", "")[0], "かなし");
        assert!(m.remove("かなあ", "かなあ"));
        assert!(words(&m, "かなあ", "").is_empty());
        assert_eq!(words(&m, "かな", "").len(), 8);
    }

    #[test]
    fn delayed_restore_merges_counts_and_keeps_the_newer_context() {
        let mut m = Memory::default();
        m.learn("かみ", "紙", "印刷");
        let mut recent = Memory::default();
        recent.learn("かみ", "神", "神社");
        recent.learn("かみ", "紙", "用紙");
        m.merge(recent);
        assert_eq!(m.lookup("かみ", "")[0].hits, 2);
        assert_eq!(words(&m, "かみ", "神社")[0], "神");
        assert_eq!(words(&m, "かみ", "印刷")[0], "紙");
        assert_eq!(words(&m, "かみ", "用紙")[0], "紙");
    }
}
