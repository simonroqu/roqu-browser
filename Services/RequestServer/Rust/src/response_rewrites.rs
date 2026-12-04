/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! personal: Replaces bytes in the bodies of responses whose URL starts with a prefix, before the page or the disk
//! cache sees them. Rules come from the profile's ResponseRewrites.txt, one per line: "<url prefix> <from> <to>",
//! split at whitespace, '#' starts a comment. "from" and "to" must be just as long, so the body keeps its
//! Content-Length.

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct ResponseRewrite {
    pub url_prefix: Vec<u8>,
    pub from: Vec<u8>,
    pub to: Vec<u8>,
}

pub fn parse_response_rewrites(rules: &[u8]) -> Vec<ResponseRewrite> {
    let mut rewrites = Vec::new();
    for line in rules.split(|&byte| byte == b'\n') {
        let line = line.trim_ascii();
        if line.is_empty() || line.starts_with(b"#") {
            continue;
        }
        let parts: Vec<&[u8]> = line
            .split(|byte| byte.is_ascii_whitespace())
            .filter(|part| !part.is_empty())
            .collect();
        if parts.len() != 3 || parts[1].len() != parts[2].len() {
            ak::warnln!(
                "ResponseRewrites.txt: Ignoring \"{}\": it needs a URL prefix and two strings of the same length",
                String::from_utf8_lossy(line)
            );
            continue;
        }
        rewrites.push(ResponseRewrite {
            url_prefix: parts[0].to_vec(),
            from: parts[1].to_vec(),
            to: parts[2].to_vec(),
        });
    }
    rewrites
}

/// Rewrites one response body as it arrives in chunks.
pub struct ResponseRewriter {
    rewrites: Vec<ResponseRewrite>,
    pending: Vec<u8>,
    longest_from: usize,
}

impl ResponseRewriter {
    /// A rewriter with the rules for the URL, or None if there are none.
    pub fn for_url(rewrites: &[ResponseRewrite], url: &str) -> Option<Self> {
        let rewrites: Vec<_> = rewrites
            .iter()
            .filter(|rewrite| url.as_bytes().starts_with(&rewrite.url_prefix))
            .cloned()
            .collect();
        if rewrites.is_empty() {
            return None;
        }
        let longest_from = rewrites.iter().map(|rewrite| rewrite.from.len()).max().unwrap_or(0);
        Some(Self {
            rewrites,
            pending: Vec::new(),
            longest_from,
        })
    }

    // ponytail: rescans the few bytes held back from the last chunk; fine for a handful of rules.
    fn rewrite_pending(&mut self) {
        for rewrite in &self.rewrites {
            let length = rewrite.from.len();
            let mut start = 0;
            while start + length <= self.pending.len() {
                if self.pending[start..start + length] == rewrite.from[..] {
                    self.pending[start..start + length].copy_from_slice(&rewrite.to);
                    start += length;
                } else {
                    start += 1;
                }
            }
        }
    }

    /// The body so far, rewritten, but for its end, which might still be the start of a match.
    pub fn feed(&mut self, bytes: &[u8]) -> Vec<u8> {
        self.pending.extend_from_slice(bytes);
        self.rewrite_pending();

        // A match that starts before the held-back end lies wholly in the bytes handed out.
        let held_back = self.pending.len().min(self.longest_from.saturating_sub(1));
        let rest = self.pending.split_off(self.pending.len() - held_back);
        std::mem::replace(&mut self.pending, rest)
    }

    /// The rest, at the end of the body.
    pub fn finish(self) -> Vec<u8> {
        self.pending
    }
}

#[cfg(test)]
mod unit_tests {
    use super::*;

    #[test]
    fn parse() {
        let rewrites = parse_response_rewrites(
            b"# comment\n\
              \n\
              https://a.test/player \"adPlacements\" \"noPlacements\"\n\
              https://a.test/x short longer\n\
              https://a.test/y only-two\n  https://a.test/z\tab\tcd  \n",
        );
        assert_eq!(rewrites.len(), 2);
        assert_eq!(rewrites[0].url_prefix, b"https://a.test/player");
        assert_eq!(rewrites[0].from, b"\"adPlacements\"");
        assert_eq!(rewrites[0].to, b"\"noPlacements\"");
        assert_eq!(rewrites[1].from, b"ab");
    }

    #[test]
    fn rewrite_across_chunks() {
        let rules = parse_response_rewrites(
            b"https://a.test/player \"adPlacements\" \"noPlacements\"\n\
              https://a.test/player \"adSlots\" \"noSlots\"\n",
        );
        let body = br#"{"adPlacements":[1],"x":"adPlacements","adSlots":[2],"adPlacements":3}"#;
        let expected = br#"{"noPlacements":[1],"x":"noPlacements","noSlots":[2],"noPlacements":3}"#;
        // Every chunk size, so that a match is cut at each of its bytes once.
        for chunk_size in 1..=body.len() {
            let mut rewriter = ResponseRewriter::for_url(&rules, "https://a.test/player?key=1").unwrap();
            let mut out = Vec::new();
            for chunk in body.chunks(chunk_size) {
                out.extend(rewriter.feed(chunk));
            }
            out.extend(rewriter.finish());
            assert_eq!(out, expected, "chunk size {chunk_size}");
        }

        // Other URLs stay as they are.
        assert!(ResponseRewriter::for_url(&rules, "https://a.test/next").is_none());
    }
}
