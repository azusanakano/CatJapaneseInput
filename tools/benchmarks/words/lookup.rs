// Standalone microbenchmark of the same trie used by catj_core.
#[path = "../../../native/mozc/rust/src/words.rs"]
#[allow(dead_code)]
mod words;

use std::hint::black_box;
use std::time::Instant;

fn key(i: usize) -> String {
    std::iter::once('に')
        .chain((0..4).map(|k| char::from_u32('あ' as u32 + ((i >> (k * 5)) & 31) as u32).unwrap()))
        .collect()
}

fn main() {
    for count in [100, 100_000] {
        let mut trie = words::Memory::default();
        for i in 0..count {
            let k = key(i);
            assert!(trie.learn(&k, &k, if i % 2 == 0 { "会議" } else { "資料" }));
        }
        let queries: Vec<_> = (0..10_000)
            .map(|i| {
                let mut k = key((i * 7919) % count);
                k.truncate([6, 12, 15][i % 3]);
                k
            })
            .collect();
        for q in &queries {
            assert!((1..=8).contains(&trie.lookup(q, "会議").len()));
        }
        let mut ns = Vec::with_capacity(queries.len() * 10);
        for _ in 0..10 {
            for q in &queries {
                let start = Instant::now();
                black_box(trie.lookup(black_box(q), "会議"));
                ns.push(start.elapsed().as_nanos());
            }
        }
        ns.sort_unstable();
        let bytes = trie.encode().len();
        println!(
            "{count} words, {bytes} bytes before compression, {} lookups, p50 {} ns, p95 {} ns",
            ns.len(),
            ns[ns.len() / 2 - 1],
            ns[ns.len() * 95 / 100 - 1]
        );
    }
}
