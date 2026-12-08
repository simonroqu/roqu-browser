/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Roqu's spell checker where the system has none for the browser (Linux, Windows): Hunspell dictionaries, read by
//! spellbook, checked in every language the user picked at once. LibWebView's C++ only hands the answers to the pages.

use crate::ffi_bytes::FfiBytes;
use crate::rust_panic::abort_on_panic;
use spellbook::Dictionary;
use std::collections::{HashMap, HashSet};
use std::ffi::c_void;
use std::path::{Path, PathBuf};

/// The words of `text` that a dictionary should check, as (offset, length) in UTF-16 code units, with the word.
/// Left out: chunks (between spaces) that hold digits or look like an address, a path or code; single letters; and
/// words with a capital after the first letter (acronyms, camelCase).
// ponytail: a simple word rule instead of Unicode's word boundaries (UAX #29); scripts without spaces (Chinese, Thai)
// are one long word, which their dictionaries don't have anyway.
pub fn words(text: &str) -> Vec<(u32, u32, String)> {
    let mut words = Vec::new();
    let mut utf16_offset = 0u32;
    let chars: Vec<(usize, char)> = text.char_indices().collect();
    let skipped_chunk = |chunk: &str| {
        chunk
            .chars()
            .any(|c| c.is_ascii_digit() || matches!(c, '@' | '/' | '\\' | '_' | '=' | '#' | '<' | '>' | '{' | '}'))
            || chunk.contains("www.")
    };
    let mut index = 0;
    while index < chars.len() {
        let (_, c) = chars[index];
        if c.is_whitespace() {
            utf16_offset += c.len_utf16() as u32;
            index += 1;
            continue;
        }
        // One chunk: up to the next space.
        let chunk_first = index;
        while index < chars.len() && !chars[index].1.is_whitespace() {
            index += 1;
        }
        let chunk_start = chars[chunk_first].0;
        let chunk_end = chars.get(index).map_or(text.len(), |&(offset, _)| offset);
        let chunk = &text[chunk_start..chunk_end];
        if skipped_chunk(chunk) {
            utf16_offset += chunk.encode_utf16().count() as u32;
            continue;
        }
        // The words of the chunk: letters, with an apostrophe between two letters (don't, l’homme).
        let chunk_chars: Vec<char> = chunk.chars().collect();
        let mut position = 0;
        let mut chunk_utf16 = utf16_offset;
        while position < chunk_chars.len() {
            if !chunk_chars[position].is_alphabetic() {
                chunk_utf16 += chunk_chars[position].len_utf16() as u32;
                position += 1;
                continue;
            }
            let word_utf16 = chunk_utf16;
            let mut word = String::new();
            while position < chunk_chars.len() {
                let c = chunk_chars[position];
                let joins = matches!(c, '\'' | '’')
                    && word.chars().last().is_some_and(char::is_alphabetic)
                    && chunk_chars.get(position + 1).is_some_and(|next| next.is_alphabetic());
                if !c.is_alphabetic() && !joins {
                    break;
                }
                word.push(if c == '’' { '\'' } else { c });
                chunk_utf16 += c.len_utf16() as u32;
                position += 1;
            }
            let has_inner_capital = word.chars().skip(1).any(char::is_uppercase);
            if word.chars().count() > 1 && !has_inner_capital {
                words.push((word_utf16, chunk_utf16 - word_utf16, word));
            }
        }
        utf16_offset = chunk_utf16;
    }
    words
}

/// A dictionary's two files, and the language it is for (e.g. de-AT).
#[derive(Clone, Debug, Eq, PartialEq)]
pub struct DictionaryFiles {
    pub language: String,
    pub aff: PathBuf,
    pub dic: PathBuf,
}

/// The Hunspell dictionaries in `directories`: pairs `<language>.aff` and `<language>.dic` (as Linux distributions
/// and LibreOffice name them, e.g. de_DE), and folders `<language>/index.aff` and `index.dic` (as Roqu downloads them).
/// A language found in an earlier directory wins. Sorted by language.
pub fn find_dictionaries(directories: &[PathBuf]) -> Vec<DictionaryFiles> {
    let mut found: Vec<DictionaryFiles> = Vec::new();
    for directory in directories {
        let Ok(entries) = std::fs::read_dir(directory) else {
            continue;
        };
        let mut names: Vec<PathBuf> = entries
            .filter_map(|entry| entry.ok().map(|entry| entry.path()))
            .collect();
        names.sort();
        for path in names {
            let candidate = if path.is_dir() {
                let (aff, dic) = (path.join("index.aff"), path.join("index.dic"));
                path.file_name()
                    .map(|name| (name.to_string_lossy().into_owned(), aff, dic))
            } else if path.extension().is_some_and(|extension| extension == "aff") {
                path.file_stem().map(|stem| {
                    (
                        stem.to_string_lossy().into_owned(),
                        path.clone(),
                        path.with_extension("dic"),
                    )
                })
            } else {
                None
            };
            let Some((name, aff, dic)) = candidate else {
                continue;
            };
            let language = name.replace('_', "-");
            if aff.is_file() && dic.is_file() && !found.iter().any(|files| files.language == language) {
                found.push(DictionaryFiles { language, aff, dic });
            }
        }
    }
    found.sort_by(|a, b| a.language.cmp(&b.language));
    found
}

/// The text of a dictionary file, in the encoding its .aff names with SET (UTF-8 or ISO 8859-1; dictionaries of
/// distributions still use the latter for some languages).
fn decode(bytes: Vec<u8>, utf8: bool) -> String {
    if utf8 {
        return String::from_utf8(bytes).unwrap_or_else(|error| String::from_utf8_lossy(error.as_bytes()).into_owned());
    }
    // ponytail: every other SET is read as ISO 8859-1, whose bytes are the first 256 code points.
    bytes.into_iter().map(char::from).collect()
}

pub fn read_dictionary(files: &DictionaryFiles) -> Option<Dictionary> {
    let aff = std::fs::read(&files.aff).ok()?;
    let dic = std::fs::read(&files.dic).ok()?;
    let set_line = aff
        .split(|&byte| byte == b'\n')
        .find(|line| line.starts_with(b"SET "))
        .map(|line| String::from_utf8_lossy(line).to_ascii_uppercase());
    let utf8 = set_line.is_none_or(|line| line.contains("UTF-8") || line.contains("UTF8"));
    Dictionary::new(&decode(aff, utf8), &decode(dic, utf8)).ok()
}

/// What the user told the checker: words to learn for good (kept in a file of the profile, one per line), and words to
/// ignore in one tab (a document tag) only.
pub struct Speller {
    dictionaries: Vec<Dictionary>,
    learned: HashSet<String>,
    learned_path: Option<PathBuf>,
    ignored: HashMap<i64, HashSet<String>>,
}

impl Speller {
    pub fn new(learned_path: Option<PathBuf>) -> Self {
        let learned = learned_path
            .as_deref()
            .and_then(|path| std::fs::read_to_string(path).ok())
            .map(|words| {
                words
                    .lines()
                    .map(str::trim)
                    .filter(|word| !word.is_empty())
                    .map(String::from)
                    .collect()
            })
            .unwrap_or_default();
        Self {
            dictionaries: Vec::new(),
            learned,
            learned_path,
            ignored: HashMap::new(),
        }
    }

    /// Replaces the dictionaries; one that doesn't read is left out.
    pub fn set_dictionaries(&mut self, files: &[DictionaryFiles]) {
        self.dictionaries = files.iter().filter_map(read_dictionary).collect();
    }

    #[cfg(test)]
    fn add_dictionary(&mut self, dictionary: Dictionary) {
        self.dictionaries.push(dictionary);
    }

    fn is_correct(&self, tag: i64, word: &str) -> bool {
        self.learned.contains(word)
            || self.ignored.get(&tag).is_some_and(|ignored| ignored.contains(word))
            || self.dictionaries.iter().any(|dictionary| dictionary.check(word))
    }

    /// The misspelled words of `text`, as (offset, length) in UTF-16 code units. Nothing without a dictionary.
    pub fn misspellings(&self, tag: i64, text: &str) -> Vec<(u32, u32)> {
        if self.dictionaries.is_empty() {
            return Vec::new();
        }
        words(text)
            .into_iter()
            .filter(|(_, _, word)| !self.is_correct(tag, word))
            .map(|(offset, length, _)| (offset, length))
            .collect()
    }

    /// Corrections for `word` from every dictionary, each once, the first dictionary's first.
    pub fn guesses(&self, word: &str) -> Vec<String> {
        let word = word.replace('’', "'");
        let mut guesses: Vec<String> = Vec::new();
        for dictionary in &self.dictionaries {
            let mut found = Vec::new();
            dictionary.suggest(&word, &mut found);
            for guess in found {
                if !guesses.contains(&guess) {
                    guesses.push(guess);
                }
            }
        }
        guesses
    }

    pub fn ignore(&mut self, tag: i64, word: &str) {
        self.ignored.entry(tag).or_default().insert(word.replace('’', "'"));
    }

    pub fn forget_tag(&mut self, tag: i64) {
        self.ignored.remove(&tag);
    }

    /// Learns the word for good, also in the file. Returns whether the file was written.
    pub fn learn(&mut self, word: &str) -> bool {
        use std::io::Write;
        let word = word.replace('’', "'");
        if word.trim().is_empty() || word.contains('\n') || !self.learned.insert(word.clone()) {
            return true;
        }
        let Some(path) = &self.learned_path else {
            return true;
        };
        path.parent()
            .is_some_and(|directory| std::fs::create_dir_all(directory).is_ok())
            && std::fs::OpenOptions::new()
                .create(true)
                .append(true)
                .open(path)
                .and_then(|mut file| writeln!(file, "{word}"))
                .is_ok()
    }
}

fn utf16_string(text: *const u16, length: usize) -> String {
    // SAFETY: The caller of the C ABI says the text is valid.
    String::from_utf16_lossy(unsafe { ak::slice_from_raw_parts(text, length) })
}

/// # Safety
/// The bytes are valid for the call. Destroy it with `webview_speller_destroy()`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_speller_create(learned_path: FfiBytes) -> *mut Speller {
    abort_on_panic(|| {
        // SAFETY: The caller says so.
        let path = unsafe { learned_path.to_string_lossy() };
        let path = (!path.is_empty()).then(|| PathBuf::from(path));
        Box::into_raw(Box::new(Speller::new(path)))
    })
}

/// # Safety
/// `speller` comes from `webview_speller_create()` and is not used again.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_speller_destroy(speller: *mut Speller) {
    // SAFETY: The caller says so.
    abort_on_panic(|| drop(unsafe { Box::from_raw(speller) }));
}

/// Gives `on_dictionary` each dictionary in the directories (see `find_dictionaries()`).
///
/// # Safety
/// `directories` points to `count` paths, valid for the call. `on_dictionary` takes `context`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_find_dictionaries(
    directories: *const FfiBytes,
    count: usize,
    context: *mut c_void,
    on_dictionary: unsafe extern "C" fn(context: *mut c_void, language: FfiBytes, aff: FfiBytes, dic: FfiBytes),
) {
    abort_on_panic(|| {
        // SAFETY: The caller says so.
        let directories: Vec<PathBuf> = unsafe { ak::slice_from_raw_parts(directories, count) }
            .iter()
            // SAFETY: The caller says so.
            .map(|directory| PathBuf::from(unsafe { directory.to_string_lossy() }))
            .collect();
        for files in find_dictionaries(&directories) {
            let (aff, dic) = (files.aff.to_string_lossy(), files.dic.to_string_lossy());
            // SAFETY: The callback takes the context, and the bytes live for the call.
            unsafe {
                on_dictionary(
                    context,
                    FfiBytes::from_slice(files.language.as_bytes()),
                    FfiBytes::from_slice(aff.as_bytes()),
                    FfiBytes::from_slice(dic.as_bytes()),
                );
            }
        }
    });
}

/// Checks with the dictionaries at `aff_paths[i]`/`dic_paths[i]` from now on.
///
/// # Safety
/// `speller` is alive; both point to `count` paths, valid for the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_speller_set_dictionaries(
    speller: *mut Speller,
    aff_paths: *const FfiBytes,
    dic_paths: *const FfiBytes,
    count: usize,
) {
    abort_on_panic(|| {
        // SAFETY: The caller says so.
        let (affs, dics) = unsafe {
            (
                ak::slice_from_raw_parts(aff_paths, count),
                ak::slice_from_raw_parts(dic_paths, count),
            )
        };
        let files: Vec<DictionaryFiles> = affs
            .iter()
            .zip(dics)
            .map(|(aff, dic)| DictionaryFiles {
                language: String::new(),
                // SAFETY: The caller says so.
                aff: Path::new(&unsafe { aff.to_string_lossy() }).to_path_buf(),
                // SAFETY: The caller says so.
                dic: Path::new(&unsafe { dic.to_string_lossy() }).to_path_buf(),
            })
            .collect();
        // SAFETY: The caller says so.
        unsafe { (*speller).set_dictionaries(&files) };
    });
}

/// Gives `on_misspelling` each misspelled word of the text, in UTF-16 code units.
///
/// # Safety
/// `speller` is alive; `text` points to `length` code units. `on_misspelling` takes `context`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_speller_check(
    speller: *const Speller,
    tag: i64,
    text: *const u16,
    length: usize,
    context: *mut c_void,
    on_misspelling: unsafe extern "C" fn(context: *mut c_void, offset: u32, length: u32),
) {
    abort_on_panic(|| {
        // SAFETY: The caller says so.
        let speller = unsafe { &*speller };
        for (offset, length) in speller.misspellings(tag, &utf16_string(text, length)) {
            // SAFETY: The callback takes the context.
            unsafe { on_misspelling(context, offset, length) };
        }
    });
}

/// Gives `on_guess` each correction for the word, as UTF-8.
///
/// # Safety
/// As for `webview_speller_check()`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_speller_guesses(
    speller: *const Speller,
    word: *const u16,
    length: usize,
    context: *mut c_void,
    on_guess: unsafe extern "C" fn(context: *mut c_void, guess: FfiBytes),
) {
    abort_on_panic(|| {
        // SAFETY: The caller says so.
        let speller = unsafe { &*speller };
        for guess in speller.guesses(&utf16_string(word, length)) {
            // SAFETY: The callback takes the context, and the bytes live for the call.
            unsafe { on_guess(context, FfiBytes::from_slice(guess.as_bytes())) };
        }
    });
}

/// # Safety
/// `speller` is alive; `word` points to `length` code units.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_speller_ignore(speller: *mut Speller, tag: i64, word: *const u16, length: usize) {
    // SAFETY: The caller says so.
    abort_on_panic(|| unsafe { (*speller).ignore(tag, &utf16_string(word, length)) });
}

/// # Safety
/// As for `webview_speller_ignore()`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_speller_learn(speller: *mut Speller, word: *const u16, length: usize) -> bool {
    // SAFETY: The caller says so.
    abort_on_panic(|| unsafe { (*speller).learn(&utf16_string(word, length)) })
}

/// # Safety
/// `speller` is alive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_speller_forget_tag(speller: *mut Speller, tag: i64) {
    // SAFETY: The caller says so.
    abort_on_panic(|| unsafe { (*speller).forget_tag(tag) });
}

#[cfg(test)]
mod tests {
    use super::*;

    fn dictionary(words: &[&str]) -> Dictionary {
        let dic = format!("{}\n{}\n", words.len(), words.join("\n"));
        Dictionary::new("SET UTF-8\nTRY esianrtolcdugmphbyfvkwz'\nWORDCHARS '\n", &dic).unwrap()
    }

    #[test]
    fn finds_the_words_to_check() {
        let found: Vec<(u32, u32, String)> = words("Hällo wörld, don’t x NASA iPhone 3rd foo@bar.de a/b ok-ay");
        let names: Vec<&str> = found.iter().map(|(_, _, word)| word.as_str()).collect();
        assert_eq!(names, ["Hällo", "wörld", "don't", "ok", "ay"]);
        // Offsets are in UTF-16 code units: an emoji takes two.
        let found = words("😀 abc");
        assert_eq!(found, [(3, 3, "abc".to_string())]);
    }

    #[test]
    fn checks_with_every_dictionary_and_what_the_user_said() {
        let path = std::env::temp_dir()
            .join(format!("roqu-spelling-test-{}", std::process::id()))
            .join("words.txt");
        let mut speller = Speller::new(Some(path.clone()));
        assert!(speller.misspellings(1, "anything goes").is_empty());

        speller.add_dictionary(dictionary(&["hello", "world"]));
        speller.add_dictionary(dictionary(&["hallo", "welt"]));
        assert_eq!(speller.misspellings(1, "hello welt wrold"), [(11, 5)]);
        assert_eq!(speller.guesses("wrold").first().map(String::as_str), Some("world"));

        speller.ignore(1, "wrold");
        assert!(speller.misspellings(1, "wrold").is_empty());
        assert_eq!(speller.misspellings(2, "wrold"), [(0, 5)]);
        speller.forget_tag(1);
        assert_eq!(speller.misspellings(1, "wrold"), [(0, 5)]);

        assert!(speller.learn("Roqu"));
        assert!(speller.misspellings(3, "Roqu").is_empty());
        assert!(Speller::new(Some(path.clone())).learned.contains("Roqu"));
        std::fs::remove_dir_all(path.parent().unwrap()).unwrap();
    }

    #[test]
    fn finds_dictionaries_in_both_layouts() {
        let root = std::env::temp_dir().join(format!("roqu-dictionaries-test-{}", std::process::id()));
        let (own, system) = (root.join("own"), root.join("system"));
        std::fs::create_dir_all(own.join("de")).unwrap();
        std::fs::create_dir_all(&system).unwrap();
        for path in [
            own.join("de/index.aff"),
            own.join("de/index.dic"),
            system.join("de.aff"),
            system.join("de.dic"),
        ] {
            std::fs::write(path, "").unwrap();
        }
        for path in [
            system.join("en_GB.aff"),
            system.join("en_GB.dic"),
            system.join("lonely.aff"),
        ] {
            std::fs::write(path, "").unwrap();
        }
        let found = find_dictionaries(&[own.clone(), system]);
        let languages: Vec<&str> = found.iter().map(|files| files.language.as_str()).collect();
        assert_eq!(languages, ["de", "en-GB"]);
        assert_eq!(found[0].aff, own.join("de/index.aff"));
        std::fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn reads_latin1_dictionaries() {
        let root = std::env::temp_dir().join(format!("roqu-latin1-test-{}", std::process::id()));
        std::fs::create_dir_all(&root).unwrap();
        let files = DictionaryFiles {
            language: "de".into(),
            aff: root.join("de.aff"),
            dic: root.join("de.dic"),
        };
        std::fs::write(&files.aff, b"SET ISO8859-1\n").unwrap();
        std::fs::write(&files.dic, b"1\nM\xfcnchen\n").unwrap();
        assert!(read_dictionary(&files).unwrap().check("München"));
        std::fs::remove_dir_all(root).unwrap();
    }
}
