/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Roqu's translator where the system has none for the browser (Linux, Windows): Firefox's translation models, run on
//! this computer by fxtranslate. LibWebView's C++ (LocalTranslator) downloads the models and talks to the pages.

use crate::ffi_bytes::FfiBytes;
use crate::rust_panic::abort_on_panic;
use fxtranslate::engine::Engine;
use fxtranslate::shortlist::Shortlist;
use fxtranslate::spm::SpmVocab;
use sha2::{Digest, Sha256};
use std::collections::{HashMap, VecDeque};
use std::ffi::c_void;
use std::io::Read;
use std::ops::Range;
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::path::{Path, PathBuf};
use std::sync::{Arc, Condvar, Mutex, OnceLock, Weak};
use std::thread::JoinHandle;
use tinyjson::JsonValue;

/// The languages with models from and to English, as Firefox names them. Norwegian Nynorsk can only be read.
// ponytail: a fixed list, so Mozilla is only asked once the user downloads a language; extend it when they add some.
const LANGUAGES: &[&str] = &[
    "af", "ar", "az", "be", "bg", "bn", "bs", "ca", "cs", "da", "de", "el", "es", "et", "eu", "fa", "fi", "fr", "gl",
    "gu", "he", "hi", "hr", "hu", "id", "is", "it", "ja", "kn", "ko", "lt", "lv", "ml", "mr", "ms", "nb", "nl", "pl",
    "pt", "ro", "ru", "sk", "sl", "sq", "sr", "sv", "ta", "te", "th", "tl", "tr", "ug", "uk", "ur", "vi", "zh-Hans",
    "zh-Hant",
];

/// The models' name for a BCP 47 language tag, if there is a model for it.
fn model_language(tag: &str) -> Option<&'static str> {
    let tag = tag.to_ascii_lowercase().replace('_', "-");
    let mut subtags = tag.split('-');
    let primary = match subtags.next()? {
        "en" => return Some("en"),
        "nn" => return Some("nn"),
        "zh" if subtags.any(|subtag| matches!(subtag, "hant" | "tw" | "hk" | "mo")) => "zh-Hant",
        "zh" => "zh-Hans",
        "no" => "nb",
        "iw" => "he",
        "fil" => "tl",
        primary => return LANGUAGES.iter().copied().find(|language| *language == primary),
    };
    Some(primary)
}

/// The models that translate `source` into `target`, one after the other: every model is from or to English.
fn legs(source: &str, target: &str) -> Vec<(&'static str, &'static str)> {
    let (Some(source), Some(target)) = (model_language(source), model_language(target)) else {
        return Vec::new();
    };
    if source == target || target == "nn" {
        return Vec::new();
    }
    if source == "en" || target == "en" {
        return vec![(source, target)];
    }
    vec![(source, "en"), ("en", target)]
}

/// The language of a page's text, or nothing if the language it declares is the better guess.
fn detect_language(text: &str, declared: Option<&str>) -> Option<&'static str> {
    let info = whatlang::detect(text)?;
    if !info.is_reliable() || text.chars().count() < 40 {
        return None;
    }
    use whatlang::Lang::*;
    let detected = match info.lang() {
        Afr => "af",
        Ara => "ar",
        Aze => "az",
        Bel => "be",
        Ben => "bn",
        Bul => "bg",
        Cat => "ca",
        Ces => "cs",
        Cmn => "zh",
        Dan => "da",
        Deu => "de",
        Ell => "el",
        Eng => "en",
        Est => "et",
        Fin => "fi",
        Fra => "fr",
        Guj => "gu",
        Heb => "he",
        Hin => "hi",
        Hrv => "hr",
        Hun => "hu",
        Ind => "id",
        Ita => "it",
        Jpn => "ja",
        Kan => "kn",
        Kor => "ko",
        Lav => "lv",
        Lit => "lt",
        Mal => "ml",
        Mar => "mr",
        Nld => "nl",
        Nob => "nb",
        Pes => "fa",
        Pol => "pl",
        Por => "pt",
        Ron => "ro",
        Rus => "ru",
        Slk => "sk",
        Slv => "sl",
        Spa => "es",
        Srp => "sr",
        Swe => "sv",
        Tam => "ta",
        Tel => "te",
        Tgl => "tl",
        Tha => "th",
        Tur => "tr",
        Ukr => "uk",
        Urd => "ur",
        Vie => "vi",
        _ => return None,
    };
    // The page knows better where the detector can't: languages it takes for a close relative it knows, and which
    // Chinese it is.
    let declared = declared.and_then(model_language).unwrap_or_default();
    let is_close = match detected {
        "zh" => declared.starts_with("zh"),
        "hr" | "sr" | "sl" => matches!(declared, "hr" | "sr" | "bs" | "sl"),
        "nb" | "da" => matches!(declared, "nb" | "nn" | "da" | "is"),
        "id" => declared == "ms",
        "es" | "pt" | "ca" => matches!(declared, "gl" | "eu" | "ca"),
        "ar" | "fa" | "ur" => declared == "ug",
        _ => false,
    };
    (!is_close).then_some(detected)
}

/// Where Mozilla publishes its models for everyone, and the list of them there.
/// NB: The servers Firefox gets the same models from (Remote Settings) are for Firefox alone, and refuse Roqu.
const MODELS_URL: &str = "https://storage.googleapis.com/moz-fx-translations-data--303e-prod-translations-data";
const MODEL_LIST_URL: &str =
    "https://storage.googleapis.com/moz-fx-translations-data--303e-prod-translations-data/db/models.json";

/// The files of the released model for a pair: (its type, e.g. "model" or "lex", its address, its SHA-256 unpacked if
/// the list has it).
fn model_files(list: &str, source: &str, target: &str) -> Option<Vec<(&'static str, String, String)>> {
    let name = |language: &str| match language {
        "zh-Hans" => "zh".to_owned(),
        "zh-Hant" => "zh_hant".to_owned(),
        // One model reads all three.
        "bs" | "hr" | "sr" if target == "en" => "hbs".to_owned(),
        _ => language.to_owned(),
    };
    let get = |value: &JsonValue, key: &str| value.get::<HashMap<String, JsonValue>>()?.get(key).cloned();
    let text = |value: &JsonValue, key: &str| get(value, key)?.get::<String>().cloned();

    let list: JsonValue = list.parse().ok()?;
    let models = get(&get(&list, "models")?, &format!("{}-{}", name(source), name(target)))?;
    let model = ["Release", "Release Desktop", "Nightly"].iter().find_map(|status| {
        let models = models.get::<Vec<JsonValue>>()?;
        models
            .iter()
            .find(|model| text(model, "releaseStatus").as_deref() == Some(status))
    })?;

    let available = get(model, "files")?;
    let mut files = Vec::new();
    for (file_type, key) in [
        ("model", "model"),
        ("lex", "lexicalShortlist"),
        ("vocab", "vocab"),
        ("srcvocab", "srcVocab"),
        ("trgvocab", "trgVocab"),
    ] {
        if let Some(file) = get(&available, key) {
            let url = format!("{MODELS_URL}/{}", text(&file, "path")?);
            files.push((file_type, url, text(&file, "uncompressedHash").unwrap_or_default()));
        }
    }
    let has = |file_type: &str| files.iter().any(|(name, ..)| *name == file_type);
    (has("model") && (has("vocab") || (has("srcvocab") && has("trgvocab")))).then_some(files)
}

/// The most a file of a model may unpack to. The biggest has about 60 MB.
const MAXIMUM_UNPACKED_SIZE: u64 = 512 << 20;

fn unpack(packed: &[u8], sha256: &str) -> Result<Vec<u8>, String> {
    let mut unpacked = Vec::new();
    flate2::read::GzDecoder::new(packed)
        .take(MAXIMUM_UNPACKED_SIZE)
        .read_to_end(&mut unpacked)
        .map_err(|error| error.to_string())?;
    let hash: String = Sha256::digest(&unpacked)
        .iter()
        .map(|byte| format!("{byte:02x}"))
        .collect();
    if !sha256.is_empty() && hash != sha256 {
        return Err("The file is not the one in the list".into());
    }
    Ok(unpacked)
}

/// Unpacks and checks a pair's files, and puts them into `directory`, which only exists once they are all there.
fn install(directory: &Path, files: &[(String, Vec<u8>, String)]) -> Result<(), String> {
    let partial = directory.with_extension("partial");
    let _ = std::fs::remove_dir_all(&partial);
    std::fs::create_dir_all(&partial).map_err(|error| error.to_string())?;
    for (name, packed, sha256) in files {
        std::fs::write(partial.join(name), unpack(packed, sha256)?).map_err(|error| error.to_string())?;
    }
    let _ = std::fs::remove_dir_all(directory);
    std::fs::rename(&partial, directory).map_err(|error| error.to_string())
}

struct Model {
    engine: Engine,
    source_vocabulary: SpmVocab,
}

// SAFETY: The engine is shared between threads by design. It isn't marked as movable to another only because of the
// pointers to its prepared matrices, which are plain memory of their own.
unsafe impl Send for Model {}

impl Model {
    fn load(directory: &Path) -> Result<Model, String> {
        let shared = directory.join("vocab");
        let (source, target) = if shared.is_file() {
            (shared.clone(), shared)
        } else {
            (directory.join("srcvocab"), directory.join("trgvocab"))
        };
        let mut engine = Engine::load(directory.join("model"), &source, target)?;
        let shortlist = directory.join("lex");
        if shortlist.is_file() {
            engine = engine.with_shortlist(Shortlist::load(shortlist).map_err(|error| error.to_string())?);
        }
        let source_vocabulary = SpmVocab::load(source).map_err(|error| error.to_string())?;
        Ok(Model {
            engine,
            source_vocabulary,
        })
    }
}

/// A stretch of a paragraph from one place in the page (Web::TranslationRun).
#[derive(Clone, Debug, PartialEq)]
struct Run {
    text: String,
    token: u32,
    keep_as_is: bool,
}

/// Words that end in a full stop without ending the sentence.
const ABBREVIATIONS: &[&str] = &[
    "dr", "mr", "mrs", "ms", "prof", "st", "vs", "no", "nr", "ca", "bzw", "etc", "inc", "ltd", "jr", "sr", "fig",
    "vol", "approx", "usw", "vgl", "bspw", "ggf", "evtl", "sog", "tel", "str", "mme", "cf",
];

/// The sentences of `text`, without the white space around them.
fn sentences(text: &str) -> Vec<Range<usize>> {
    let mut sentences = Vec::new();
    let mut add = |start: usize, end: usize| {
        let sentence = &text[start..end];
        let start = start + (sentence.len() - sentence.trim_start().len());
        let end = start + sentence.trim().len();
        if start < end {
            sentences.push(start..end);
        }
    };
    let mut start = 0;
    let mut chars = text.char_indices().peekable();
    while let Some((index, c)) = chars.next() {
        let mut end = index + c.len_utf8();
        match c {
            '\n' | '。' | '！' | '？' | '｡' => {}
            '.' | '!' | '?' | '…' | '؟' | '۔' | '।' => {
                while let Some(&(next_index, next)) = chars.peek()
                    && matches!(
                        next,
                        '.' | '!' | '?' | '…' | '"' | '\'' | '”' | '’' | '»' | '“' | ')' | ']'
                    )
                {
                    end = next_index + next.len_utf8();
                    chars.next();
                }
                let rest = &text[end..];
                if !rest.starts_with(char::is_whitespace)
                    || rest.trim_start().starts_with(|next: char| next.is_lowercase())
                {
                    continue;
                }
                // Not after an initial, an ordinal number (3. Januar) or an abbreviation.
                let word = text[start..index]
                    .rsplit(|c: char| !c.is_alphanumeric())
                    .next()
                    .unwrap_or_default();
                let is_short_number = word.len() <= 2 && !word.is_empty() && word.bytes().all(|b| b.is_ascii_digit());
                let is_initial = word.chars().count() == 1 && word.chars().all(char::is_alphabetic) && word != "I";
                if c == '.' && (is_short_number || is_initial || ABBREVIATIONS.contains(&word.to_lowercase().as_str()))
                {
                    continue;
                }
            }
            _ => continue,
        }
        add(start, end);
        start = end;
    }
    add(start, text.len());
    sentences
}

/// The models read up to 127 tokens at a time; a longer sentence is cut at a space near its middle.
const MAXIMUM_TOKENS: usize = 120;

fn cut_to_fit(vocabulary: &SpmVocab, text: &str, range: Range<usize>, pieces: &mut Vec<Range<usize>>) {
    let part = &text[range.clone()];
    if part.chars().count() < 2 || vocabulary.encode(part).len() <= MAXIMUM_TOKENS {
        pieces.push(range);
        return;
    }
    let middle = part.len() / 2;
    let nearest = |offsets: &mut dyn Iterator<Item = usize>| {
        offsets
            .filter(|&offset| offset > 0)
            .min_by_key(|offset| offset.abs_diff(middle))
    };
    let cut = nearest(
        &mut part
            .char_indices()
            .filter(|(_, c)| c.is_whitespace())
            .map(|(offset, _)| offset),
    )
    .or_else(|| nearest(&mut part.char_indices().map(|(offset, _)| offset)))
    .unwrap_or(part.len());
    let rest = part[cut..].trim_start().len();
    cut_to_fit(vocabulary, text, range.start..range.start + cut, pieces);
    if rest > 0 {
        cut_to_fit(vocabulary, text, range.end - rest..range.end, pieces);
    }
}

/// The translated runs, put together from pieces of text that each belong to one of the source's runs.
struct Output<'a> {
    source: &'a [Run],
    pieces: Vec<(usize, String)>,
}

impl Output<'_> {
    fn push(&mut self, run: usize, text: &str) {
        if self.source[run].keep_as_is {
            // Text to keep goes in once, as it was, wherever its translation would first be.
            if !self.pieces.iter().any(|&(other, _)| other == run) {
                self.pieces.push((run, self.source[run].text.clone()));
            }
            return;
        }
        match self.pieces.last_mut() {
            Some((last, piece)) if *last == run => piece.push_str(text),
            _ => self.pieces.push((run, text.to_owned())),
        }
    }

    /// Adds a word with the space before it. Between two runs, the space goes where the source had it: into the run
    /// that starts, if it started with one, or else at the end of the one before. A run without any space around it,
    /// such as a link, only takes it if the other has none either.
    fn push_word(&mut self, run: usize, word: &str) {
        let last = self.pieces.last().map(|&(last, _)| last);
        let word_only = word.trim_start();
        if last == Some(run) || word_only.len() == word.len() {
            self.push(run, word);
            return;
        }
        let takes_space = |run: usize| !self.source[run].keep_as_is;
        let starts_with_space = |run: usize| self.source[run].text.starts_with(char::is_whitespace);
        let ends_with_space = |run: usize| self.source[run].text.ends_with(char::is_whitespace);
        match last {
            Some(last)
                if takes_space(last)
                    && !(takes_space(run)
                        && (starts_with_space(run) || (ends_with_space(run) && !ends_with_space(last)))) =>
            {
                self.push(last, " ");
                self.push(run, word_only);
            }
            _ if takes_space(run) => self.push(run, word),
            _ => {
                if let Some(other) = (0..self.source.len()).find(|&other| takes_space(other)) {
                    self.push(other, " ");
                }
                self.push(run, word_only);
            }
        }
    }
}

/// Whether the character is of a script that puts no spaces between words.
fn is_written_without_spaces(c: char) -> bool {
    matches!(c, '\u{0e00}'..='\u{0eff}' | '\u{3040}'..='\u{30ff}' | '\u{3400}'..='\u{9fff}' | '\u{20000}'..='\u{3ffff}')
}

/// Translates a paragraph, keeping track of which run each translated word comes from. Nothing if it was cancelled.
fn translate_runs(model: &Model, runs: &[Run], is_cancelled: &dyn Fn() -> bool) -> Option<Vec<Run>> {
    if runs.is_empty() {
        return Some(Vec::new());
    }
    let mut text = String::new();
    let mut starts = Vec::with_capacity(runs.len());
    for run in runs {
        starts.push(text.len());
        text.push_str(&run.text);
    }
    let run_at = |offset: usize| starts.partition_point(|&start| start <= offset).saturating_sub(1);

    let mut pieces = Vec::new();
    for sentence in sentences(&text) {
        cut_to_fit(&model.source_vocabulary, &text, sentence, &mut pieces);
    }

    let mut output = Output {
        source: runs,
        pieces: Vec::new(),
    };
    let mut done = 0;
    for piece in pieces {
        if is_cancelled() {
            return None;
        }
        // The white space between sentences stays as it was.
        if done < piece.start {
            output.push(run_at(done), &text[done..piece.start]);
        }
        done = piece.end;

        let source = &text[piece.clone()];
        let first_run = run_at(piece.start);
        let last_run = run_at(piece.end - 1);
        if !source.contains(char::is_alphabetic) {
            for run in first_run..=last_run {
                let end = starts.get(run + 1).copied().unwrap_or(text.len()).min(piece.end);
                output.push(run, &text[starts[run].max(piece.start).min(end)..end]);
            }
            continue;
        }

        let translation = model.engine.translate_aligned(source);
        if first_run == last_run {
            output.push(first_run, &translation.target_text);
            continue;
        }

        // Where each further run starts in the text the tokens' offsets are for. The vocabulary changes some
        // characters, so the start is as long as what comes before it is once changed.
        let boundaries: Vec<usize> = starts[first_run + 1..=last_run]
            .iter()
            .map(|&start| {
                let before = model.source_vocabulary.normalize(&text[piece.start..start]);
                before.encode_utf16().count()
            })
            .collect();
        let source_runs: Vec<Option<usize>> = translation
            .source_tokens
            .iter()
            .map(|token| {
                // NB: A token's last character counts, as its first may be the space before the run.
                (token.end > token.begin).then(|| first_run + boundaries.partition_point(|&start| start < token.end))
            })
            .collect();

        let units: Vec<u16> = translation.target_text.encode_utf16().collect();
        let tokens: Vec<(String, &Vec<f32>)> = translation
            .target_tokens
            .iter()
            .zip(&translation.alignments)
            .filter(|(token, _)| token.end > token.begin)
            .map(|(token, alignment)| (String::from_utf16_lossy(&units[token.begin..token.end]), alignment))
            .collect();
        let has_letters = |text: &str| text.contains(char::is_alphabetic);
        let mut words: Vec<(String, Vec<f32>, usize)> = Vec::new();
        let mut index = 0;
        let mut last_run_used = first_run;
        while index < tokens.len() {
            // The tokens of one word go to one run: the one most of the model's attention was on.
            let mut word = String::new();
            let mut weights = vec![0.0f32; last_run - first_run + 1];
            loop {
                word.push_str(&tokens[index].0);
                for (weight, run) in tokens[index].1.iter().zip(&source_runs) {
                    if let Some(run) = run {
                        weights[run - first_run] += weight;
                    }
                }
                index += 1;
                let joins = |c: char| c.is_alphanumeric() && !is_written_without_spaces(c);
                if !tokens.get(index).is_some_and(|(next, _)| next.starts_with(joins)) || !word.ends_with(joins) {
                    break;
                }
            }
            // A word doesn't go to a run that is only a full stop.
            if has_letters(&word) {
                for (weight, run) in weights.iter_mut().zip(&runs[first_run..=last_run]) {
                    if !run.keep_as_is && !has_letters(&run.text) {
                        *weight = 0.0;
                    }
                }
            }
            if let Some((run, weight)) = weights.iter().enumerate().max_by(|a, b| a.1.total_cmp(b.1))
                && *weight > 0.0
            {
                last_run_used = first_run + run;
            }
            words.push((word, weights, last_run_used));
        }
        // A run left without a word gets the one it had the most part in, from a run that has others.
        for run in first_run..=last_run {
            if runs[run].keep_as_is || !has_letters(&runs[run].text) || words.iter().any(|word| word.2 == run) {
                continue;
            }
            let part = |word: &(String, Vec<f32>, usize)| {
                let is_free = has_letters(&word.0) && words.iter().filter(|other| other.2 == word.2).count() > 1;
                if is_free { word.1[run - first_run] } else { 0.0 }
            };
            if let Some((index, part)) = words.iter().map(part).enumerate().max_by(|a, b| a.1.total_cmp(&b.1))
                && part > 0.0
            {
                words[index].2 = run;
            }
        }
        for (word, _, run) in &words {
            output.push_word(*run, word);
        }
    }
    if done < text.len() {
        output.push(run_at(done), &text[done..]);
    }
    // NB: The page leaves an element as it was if its run is missing, so a run whose words all went elsewhere is empty.
    for (index, run) in runs.iter().enumerate() {
        let is_blank = !run.text.is_empty() && run.text.trim().is_empty();
        if !run.keep_as_is && !is_blank && !output.pieces.iter().any(|&(other, _)| other == index) {
            output.pieces.push((index, String::new()));
        }
    }

    Some(
        output
            .pieces
            .into_iter()
            .map(|(run, text)| Run {
                text,
                ..runs[run].clone()
            })
            .collect(),
    )
}

/// A model that is read when it is first needed, on the thread that needs it. Nothing if it can't be read.
struct LazyModel {
    directory: PathBuf,
    model: OnceLock<Option<Model>>,
}

impl LazyModel {
    fn get(&self) -> Option<&Model> {
        self.model
            .get_or_init(|| {
                Model::load(&self.directory)
                    .inspect_err(|error| eprintln!("Could not read {}: {error}", self.directory.display()))
                    .ok()
            })
            .as_ref()
    }
}

enum Job {
    Translate {
        session: u64,
        request: u64,
        runs: Vec<Run>,
    },
    Install {
        id: u64,
        directory: PathBuf,
        files: Vec<(String, Vec<u8>, String)>,
    },
}

#[derive(Default)]
struct State {
    jobs: VecDeque<Job>,
    // The models a session translates with, one after the other. They are freed with the last session that uses them.
    sessions: HashMap<u64, Vec<Arc<LazyModel>>>,
    models: HashMap<PathBuf, Weak<LazyModel>>,
    is_stopping: bool,
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct FfiTranslationRun {
    text: FfiBytes,
    token: u32,
    keep_as_is: bool,
}

/// Called on the translator's threads. No `runs` if the text couldn't be translated.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct FfiTranslatorCallbacks {
    context: *mut c_void,
    on_translated:
        unsafe extern "C" fn(context: *mut c_void, request: u64, runs: *const FfiTranslationRun, count: usize),
    on_installed: unsafe extern "C" fn(context: *mut c_void, id: u64, succeeded: bool),
}

// SAFETY: The other side takes the calls on any thread, until webview_translator_destroy() returns.
unsafe impl Send for FfiTranslatorCallbacks {}
// SAFETY: As above.
unsafe impl Sync for FfiTranslatorCallbacks {}

struct Shared {
    state: Mutex<State>,
    wake: Condvar,
    callbacks: FfiTranslatorCallbacks,
}

impl Shared {
    fn work(&self) {
        loop {
            let mut state = self.state.lock().unwrap();
            let job = loop {
                if state.is_stopping {
                    return;
                }
                if let Some(job) = state.jobs.pop_front() {
                    break job;
                }
                state = self.wake.wait(state).unwrap();
            };
            match job {
                Job::Translate { session, request, runs } => {
                    let Some(models) = state.sessions.get(&session).cloned() else {
                        continue;
                    };
                    drop(state);
                    self.translate(session, request, runs, &models);
                }
                Job::Install { id, directory, files } => {
                    drop(state);
                    let result = catch_unwind(AssertUnwindSafe(|| install(&directory, &files)));
                    if let Ok(Err(error)) = &result {
                        eprintln!("Could not save {}: {error}", directory.display());
                    }
                    // SAFETY: See FfiTranslatorCallbacks.
                    unsafe { (self.callbacks.on_installed)(self.callbacks.context, id, matches!(result, Ok(Ok(())))) };
                }
            }
        }
    }

    fn translate(&self, session: u64, request: u64, runs: Vec<Run>, models: &[Arc<LazyModel>]) {
        let is_cancelled = || {
            let state = self.state.lock().unwrap();
            state.is_stopping || !state.sessions.contains_key(&session)
        };
        // NB: The text comes from pages. A mistake in the engine must not take the browser down with it.
        let translated = catch_unwind(AssertUnwindSafe(|| {
            models
                .iter()
                .try_fold(runs, |runs, model| translate_runs(model.get()?, &runs, &is_cancelled))
        }));
        let runs = translated.unwrap_or_default().unwrap_or_default();
        let ffi_runs: Vec<FfiTranslationRun> = runs
            .iter()
            .map(|run| FfiTranslationRun {
                text: FfiBytes::from_slice(run.text.as_bytes()),
                token: run.token,
                keep_as_is: run.keep_as_is,
            })
            .collect();
        // SAFETY: See FfiTranslatorCallbacks. The runs live until the call returns.
        unsafe { (self.callbacks.on_translated)(self.callbacks.context, request, ffi_runs.as_ptr(), ffi_runs.len()) };
    }
}

pub struct Translator {
    shared: Arc<Shared>,
    threads: Vec<JoinHandle<()>>,
}

impl Translator {
    fn new(callbacks: FfiTranslatorCallbacks) -> Self {
        Self {
            shared: Arc::new(Shared {
                state: Mutex::default(),
                wake: Condvar::new(),
                callbacks,
            }),
            threads: Vec::new(),
        }
    }

    fn add_job(&mut self, job: Job) {
        // The threads start with the first job, as most browsers never translate a page. At most half the cores.
        if self.threads.is_empty() {
            let count = std::thread::available_parallelism().map_or(1, |count| (count.get() / 2).clamp(1, 4));
            for _ in 0..count {
                let shared = self.shared.clone();
                self.threads.push(std::thread::spawn(move || shared.work()));
            }
        }
        self.shared.state.lock().unwrap().jobs.push_back(job);
        self.shared.wake.notify_one();
    }

    fn open_session(&mut self, session: u64, directories: Vec<PathBuf>) {
        let mut state = self.shared.state.lock().unwrap();
        state.models.retain(|_, model| model.strong_count() > 0);
        let models = directories
            .into_iter()
            .map(|directory| {
                state.models.get(&directory).and_then(Weak::upgrade).unwrap_or_else(|| {
                    let model = Arc::new(LazyModel {
                        directory: directory.clone(),
                        model: OnceLock::new(),
                    });
                    state.models.insert(directory, Arc::downgrade(&model));
                    model
                })
            })
            .collect();
        state.sessions.insert(session, models);
    }
}

impl Drop for Translator {
    fn drop(&mut self) {
        self.shared.state.lock().unwrap().is_stopping = true;
        self.shared.wake.notify_all();
        for thread in self.threads.drain(..) {
            let _ = thread.join();
        }
    }
}

/// Whether this computer can run the translator: its matrix kernel is built for AVX2 on x86-64.
#[unsafe(no_mangle)]
pub extern "C" fn webview_translator_is_supported() -> bool {
    #[cfg(target_arch = "x86_64")]
    return std::arch::is_x86_feature_detected!("avx2");
    #[cfg(target_arch = "aarch64")]
    return std::arch::is_aarch64_feature_detected!("i8mm");
    #[cfg(not(any(target_arch = "x86_64", target_arch = "aarch64")))]
    true
}

/// # Safety
/// The callbacks can be called on any thread until `webview_translator_destroy()` returns.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_translator_create(callbacks: FfiTranslatorCallbacks) -> *mut Translator {
    abort_on_panic(|| Box::into_raw(Box::new(Translator::new(callbacks))))
}

/// # Safety
/// `translator` is from `webview_translator_create()`, and not used after this.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_translator_destroy(translator: *mut Translator) {
    // SAFETY: The caller says so.
    abort_on_panic(|| drop(unsafe { Box::from_raw(translator) }));
}

/// The languages pages can be translated into.
///
/// # Safety
/// `on_language` takes `context`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_translation_languages(
    context: *mut c_void,
    on_language: unsafe extern "C" fn(context: *mut c_void, language: FfiBytes),
) {
    for language in LANGUAGES.iter().chain(&["en"]) {
        // SAFETY: The caller says so.
        unsafe { on_language(context, FfiBytes::from_slice(language.as_bytes())) };
    }
}

/// The models that translate from one language into another, in the order they run. None if there are none.
///
/// # Safety
/// The strings are valid, and `on_leg` takes `context`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_translation_legs(
    source: FfiBytes,
    target: FfiBytes,
    context: *mut c_void,
    on_leg: unsafe extern "C" fn(context: *mut c_void, source: FfiBytes, target: FfiBytes),
) {
    abort_on_panic(|| {
        // SAFETY: The caller says so.
        let (source, target) = unsafe { (source.to_string_lossy(), target.to_string_lossy()) };
        for (source, target) in legs(&source, &target) {
            // SAFETY: The caller says so.
            unsafe {
                on_leg(
                    context,
                    FfiBytes::from_slice(source.as_bytes()),
                    FfiBytes::from_slice(target.as_bytes()),
                )
            };
        }
    });
}

/// The language of the text, which lives forever; empty if the declared language (empty for none) is the better guess.
///
/// # Safety
/// The strings are valid.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_detect_language(text: FfiBytes, declared: FfiBytes) -> FfiBytes {
    abort_on_panic(|| {
        // SAFETY: The caller says so.
        let (text, declared) = unsafe { (text.to_string_lossy(), declared.to_string_lossy()) };
        let language = detect_language(&text, (!declared.is_empty()).then_some(&declared));
        FfiBytes::from_slice(language.unwrap_or_default().as_bytes())
    })
}

/// The address of Mozilla's list of models, which lives forever.
#[unsafe(no_mangle)]
pub extern "C" fn webview_translation_models_url() -> FfiBytes {
    FfiBytes::from_slice(MODEL_LIST_URL.as_bytes())
}

/// The files to download for a model, from Mozilla's list. None if the list doesn't have it.
///
/// # Safety
/// The strings are valid, and `on_file` takes `context`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_translation_model_files(
    list: FfiBytes,
    source: FfiBytes,
    target: FfiBytes,
    context: *mut c_void,
    on_file: unsafe extern "C" fn(context: *mut c_void, name: FfiBytes, url: FfiBytes, sha256: FfiBytes),
) {
    abort_on_panic(|| {
        // SAFETY: The caller says so.
        let (list, source, target) = unsafe {
            (
                list.to_string_lossy(),
                source.to_string_lossy(),
                target.to_string_lossy(),
            )
        };
        for (name, url, sha256) in model_files(&list, &source, &target).unwrap_or_default() {
            let [name, url, sha256] = [name, &url, &sha256].map(|string| FfiBytes::from_slice(string.as_bytes()));
            // SAFETY: The caller says so.
            unsafe { on_file(context, name, url, sha256) };
        }
    });
}

/// A downloaded file of a model, still packed.
#[repr(C)]
pub struct FfiModelFile {
    name: FfiBytes,
    packed: FfiBytes,
    sha256: FfiBytes,
}

/// Unpacks a model into `directory`, then calls `on_installed` with `id`.
///
/// # Safety
/// `translator` is from `webview_translator_create()`; `files` points to `count` valid files.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_translator_install(
    translator: *mut Translator,
    id: u64,
    directory: FfiBytes,
    files: *const FfiModelFile,
    count: usize,
) {
    abort_on_panic(|| {
        // SAFETY: The caller says so.
        let (translator, directory, files) = unsafe {
            (
                &mut *translator,
                directory.to_string_lossy(),
                ak::slice_from_raw_parts(files, count),
            )
        };
        let files = files
            .iter()
            // SAFETY: The caller says so.
            .map(|file| unsafe {
                (
                    file.name.to_string_lossy(),
                    file.packed.as_slice().to_vec(),
                    file.sha256.to_string_lossy(),
                )
            })
            .collect();
        translator.add_job(Job::Install {
            id,
            directory: directory.into(),
            files,
        });
    });
}

/// Opens a session that translates with the models in `directories`, one after the other.
///
/// # Safety
/// `translator` is from `webview_translator_create()`; `directories` points to `count` valid strings.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_translator_open_session(
    translator: *mut Translator,
    session: u64,
    directories: *const FfiBytes,
    count: usize,
) {
    abort_on_panic(|| {
        // SAFETY: The caller says so.
        let (translator, directories) = unsafe { (&mut *translator, ak::slice_from_raw_parts(directories, count)) };
        // SAFETY: The caller says so.
        let directories = directories
            .iter()
            .map(|directory| unsafe { directory.to_string_lossy() }.into());
        translator.open_session(session, directories.collect());
    });
}

/// Closes a session. What it hasn't translated yet may never be answered.
///
/// # Safety
/// `translator` is from `webview_translator_create()`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_translator_close_session(translator: *mut Translator, session: u64) {
    // SAFETY: The caller says so.
    abort_on_panic(|| {
        unsafe { &*translator }
            .shared
            .state
            .lock()
            .unwrap()
            .sessions
            .remove(&session)
    });
}

/// Translates a paragraph, then calls `on_translated` with `request`.
///
/// # Safety
/// `translator` is from `webview_translator_create()`; `runs` points to `count` valid runs.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_translator_translate(
    translator: *mut Translator,
    session: u64,
    request: u64,
    runs: *const FfiTranslationRun,
    count: usize,
) {
    abort_on_panic(|| {
        // SAFETY: The caller says so.
        let (translator, runs) = unsafe { (&mut *translator, ak::slice_from_raw_parts(runs, count)) };
        let runs = runs
            .iter()
            .map(|run| Run {
                // SAFETY: The caller says so.
                text: unsafe { run.text.to_string_lossy() },
                token: run.token,
                keep_as_is: run.keep_as_is,
            })
            .collect();
        translator.add_job(Job::Translate { session, request, runs });
    });
}

#[cfg(test)]
mod tests {
    use super::*;

    fn split(text: &str) -> Vec<&str> {
        sentences(text).into_iter().map(|range| &text[range]).collect()
    }

    #[test]
    fn splits_sentences() {
        assert_eq!(split(" One. Two!  Three? "), ["One.", "Two!", "Three?"]);
        assert_eq!(
            split("Dr. Smith paid 3.50 on 3. January. He left."),
            ["Dr. Smith paid 3.50 on 3. January.", "He left."]
        );
        assert_eq!(split("„Geh!“ Er ging, z. B. heim."), ["„Geh!“", "Er ging, z. B. heim."]);
        assert_eq!(split("一。二"), ["一。", "二"]);
        assert_eq!(split("a\nb"), ["a", "b"]);
        assert!(split("  ").is_empty());
    }

    #[test]
    fn finds_the_models_of_a_pair() {
        assert_eq!(legs("de-AT", "en-US"), [("de", "en")]);
        assert_eq!(legs("fr", "de"), [("fr", "en"), ("en", "de")]);
        assert_eq!(legs("zh-TW", "en"), [("zh-Hant", "en")]);
        assert!(legs("de", "de-CH").is_empty());
        assert!(legs("en", "nn").is_empty());
        assert!(legs("en", "tlh").is_empty());
    }

    #[test]
    fn detects_the_language() {
        let german = "Der Bundestag hat am Donnerstag ein neues Gesetz beschlossen, das im Januar in Kraft tritt.";
        assert_eq!(detect_language(german, Some("en")), Some("de"));
        assert_eq!(detect_language("Home", Some("en")), None);
        let norwegian = "Regjeringen la torsdag fram et nytt lovforslag som skal gjelde fra januar neste år.";
        assert_eq!(detect_language(norwegian, Some("nn")), None);
    }

    #[test]
    fn takes_the_released_model() {
        let list = r#"{"models": {
            "hbs-en": [
                {"releaseStatus": null, "files": {"model": {"path": "old"}, "vocab": {"path": "old"}}},
                {"releaseStatus": "Release", "files": {
                    "model": {"path": "m.gz", "uncompressedHash": "12"}, "vocab": {"path": "v.gz"}}}],
            "de-en": [{"releaseStatus": "Release", "files": {"model": {"path": "m.gz"}}}]}}"#;
        let files = model_files(list, "hr", "en").unwrap();
        assert_eq!(files[0], ("model", format!("{MODELS_URL}/m.gz"), "12".to_owned()));
        assert_eq!(files[1], ("vocab", format!("{MODELS_URL}/v.gz"), String::new()));
        assert_eq!(files.len(), 2);
        // Without its vocabulary, not in the list, not a list.
        assert!(model_files(list, "de", "en").is_none());
        assert!(model_files(list, "fr", "en").is_none());
        assert!(model_files("oops", "fr", "en").is_none());
    }

    /// With `ROQU_TRANSLATION_LIST` set to Mozilla's list: it has a model for every language offered.
    #[test]
    fn has_a_model_for_every_language() {
        let Some(list) = std::env::var_os("ROQU_TRANSLATION_LIST") else {
            return;
        };
        let list = std::fs::read_to_string(list).unwrap();
        for language in LANGUAGES {
            assert!(model_files(&list, language, "en").is_some(), "{language}-en");
            assert!(model_files(&list, "en", language).is_some(), "en-{language}");
        }
        assert!(model_files(&list, "nn", "en").is_some());
    }

    #[test]
    fn unpacks_only_the_expected_file() {
        use std::io::Write;
        let mut encoder = flate2::write::GzEncoder::new(Vec::new(), flate2::Compression::fast());
        encoder.write_all(b"abc").unwrap();
        let packed = encoder.finish().unwrap();
        let hash = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
        assert_eq!(unpack(&packed, hash).unwrap(), b"abc");
        assert_eq!(unpack(&packed, "").unwrap(), b"abc");
        assert!(unpack(&packed, "00").is_err());
        assert!(unpack(&packed[..packed.len() - 9], "").is_err());
    }

    #[test]
    fn puts_spaces_and_kept_text_where_they_belong() {
        let run = |text: &str, keep_as_is| Run {
            text: text.into(),
            token: 0,
            keep_as_is,
        };
        let source = [
            run("See ", false),
            run("docs", false),
            run(" for ", false),
            run("npm  i", true),
        ];
        let mut output = Output {
            source: &source,
            pieces: Vec::new(),
        };
        for (run, word) in [(0, "Siehe"), (1, " Doku"), (2, " für"), (3, " npm"), (3, " i")] {
            output.push_word(run, word);
        }
        let expected = [(0, "Siehe "), (1, "Doku"), (2, " für "), (3, "npm  i")];
        assert_eq!(output.pieces, expected.map(|(run, text)| (run, text.to_owned())));

        // The words after the link were before it.
        let source = [run("Sie hat heute ein ", false), run("Gesetz", false), run(".", false)];
        let mut output = Output {
            source: &source,
            pieces: Vec::new(),
        };
        for (run, word) in [(0, "She passed a"), (1, " law"), (0, " today"), (2, ".")] {
            output.push_word(run, word);
        }
        let expected = [(0, "She passed a "), (1, "law"), (0, " today"), (2, ".")];
        assert_eq!(output.pieces, expected.map(|(run, text)| (run, text.to_owned())));
    }

    /// With `ROQU_TRANSLATION_MODELS` set to a folder with the models fr-en, en-da and en-de.
    #[test]
    fn keeps_every_run_with_real_models() {
        let Some(models) = std::env::var_os("ROQU_TRANSLATION_MODELS") else {
            return;
        };
        let sentences = [
            vec![
                "Jeudi, le Parlement a adopté une ",
                "nouvelle loi",
                " qui entrera en vigueur en ",
                "janvier",
                ". Beaucoup de gens l’attendent.",
            ],
            vec!["Lisez le ", "guide complet", "."],
        ];
        for target in ["en-da", "en-de"] {
            let models = ["fr-en", target].map(|leg| Model::load(&Path::new(&models).join(leg)).unwrap());
            for sentence in &sentences {
                let mut runs: Vec<Run> = sentence
                    .iter()
                    .zip(1..)
                    .map(|(text, token)| Run {
                        text: text.to_string(),
                        token,
                        keep_as_is: false,
                    })
                    .collect();
                for model in &models {
                    runs = translate_runs(model, &runs, &|| false).unwrap();
                }
                println!("{runs:?}");
                for token in 1..=sentence.len() as u32 {
                    assert!(runs.iter().any(|run| run.token == token), "{token} of {runs:?}");
                }
                for link in runs.iter().filter(|run| run.token == 2 || run.token == 4) {
                    assert!(!link.text.is_empty() && link.text.trim() == link.text, "{runs:?}");
                }
            }
        }
    }

    /// With `ROQU_TRANSLATION_MODELS` set to a folder with the model en-de: links keep their words.
    #[test]
    fn translates_with_a_real_model() {
        let Some(models) = std::env::var_os("ROQU_TRANSLATION_MODELS") else {
            return;
        };
        let model = Model::load(&Path::new(&models).join("en-de")).unwrap();
        let run = |text: &str, token, keep_as_is| Run {
            text: text.into(),
            token,
            keep_as_is,
        };
        let runs = [
            run("Read the ", 1, false),
            run("full documentation", 2, false),
            run(" before you open an issue on ", 3, false),
            run("GitHub", 4, true),
            run(". The weather is nice today.", 5, false),
        ];
        let translated = translate_runs(&model, &runs, &|| false).unwrap();
        println!("{translated:#?}");
        let link: Vec<_> = translated.iter().filter(|run| run.token == 2).collect();
        assert_eq!(link.len(), 1);
        assert!(link[0].text.contains("Dokumentation") && !link[0].text.starts_with(' '));
        assert_eq!(
            translated
                .iter()
                .filter(|run| run.token == 4 && run.text == "GitHub")
                .count(),
            1
        );
        let text: String = translated.iter().map(|run| run.text.as_str()).collect();
        assert!(text.ends_with(". Das Wetter ist heute schön."), "{text}");
        assert!(!text.contains("  "), "{text}");

        let long = [run(&"The weather is nice and ".repeat(100), 1, false)];
        assert!(translate_runs(&model, &long, &|| false).unwrap()[0].text.len() > 1500);
        assert!(translate_runs(&model, &long, &|| true).is_none());
    }
}
