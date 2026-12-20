/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use crate::rust_panic::abort_on_panic;
use adblock::lists::FilterSet;
use adblock::lists::ParseOptions;
use adblock::lists::ParsedLine;
use adblock::lists::parse_filter;
use adblock::resources::MimeType;
use adblock::resources::Resource;
use adblock::resources::ResourceType;
use std::collections::BTreeSet;
use std::collections::HashMap;
use std::collections::HashSet;
use std::ffi::c_void;
use std::sync::Arc;
use std::sync::Mutex;

#[repr(C)]
#[derive(Default)]
pub struct ContentBlockerString {
    data: *mut u8,
    length: usize,
}

pub struct ContentBlockerEngine {
    engine: adblock::engine::Engine,
    generic_selector_list_rules: GenericSelectorListRules,
    has_cosmetic_rules: bool,
    // personal: `url_cosmetic_resources` for the last few URLs. A document asks again for each new class or id.
    cosmetic_resources_cache: Mutex<HashMap<String, Arc<adblock::cosmetic_filter_cache::UrlSpecificResources>>>,
}

/// personal: how many URLs `cosmetic_resources_cache` holds before it starts over; a page and its frames fit easily.
const COSMETIC_RESOURCES_CACHE_SIZE: usize = 32;

impl ContentBlockerEngine {
    /// The engine's `url_cosmetic_resources`, which depends on nothing but the URL, computed once per URL.
    fn url_cosmetic_resources(&self, url: &str) -> Arc<adblock::cosmetic_filter_cache::UrlSpecificResources> {
        let mut cache = self
            .cosmetic_resources_cache
            .lock()
            .unwrap_or_else(|poisoned| poisoned.into_inner());
        if let Some(resources) = cache.get(url) {
            return resources.clone();
        }
        // shortcut: starts over when full instead of evicting the oldest; an LRU if pages ever use more URLs.
        if cache.len() >= COSMETIC_RESOURCES_CACHE_SIZE {
            cache.clear();
        }
        let resources = Arc::new(self.engine.url_cosmetic_resources(url));
        cache.insert(url.to_string(), resources.clone());
        resources
    }
}

// The rules are compiled once, and every process that uses them maps the result and reads it in place. The compiled
// rules are:
//   - 1 byte: whether there are cosmetic rules
//   - 3 bytes: zero
//   - 4 bytes: the length of the selector lists, little endian
//   - 4 bytes: the length of the scriptlet resources, little endian (personal)
//   - 4 bytes: zero
//   - the selector lists of the generic rules, one per line
//   - the scriptlet resources, as JSON (personal)
//   - zero bytes up to a multiple of 8 bytes
//   - the serialized engine
const COMPILED_RULES_HEADER_LENGTH: usize = 16;

// The engine reads its rule data in place only where the serialized engine is aligned to 8 bytes. Otherwise it makes its
// own copy.
const SERIALIZED_ENGINE_ALIGNMENT: usize = 8;

/// Where the serialized engine begins in the compiled rules, or none where that is past any possible end.
fn serialized_engine_offset(selector_lists_length: usize, resources_length: usize) -> Option<usize> {
    COMPILED_RULES_HEADER_LENGTH
        .checked_add(selector_lists_length)?
        .checked_add(resources_length)?
        .checked_next_multiple_of(SERIALIZED_ENGINE_ALIGNMENT)
}

/// The compiled rules, which stay alive in C++ until this is dropped.
struct CompiledRules {
    data: *const u8,
    length: usize,
    serialized_engine_offset: usize,
    context: *mut c_void,
    release: unsafe extern "C" fn(*mut c_void),
}

// SAFETY: Nothing changes the compiled rules, and C++ lets any thread release them.
unsafe impl Send for CompiledRules {}
unsafe impl Sync for CompiledRules {}

impl CompiledRules {
    fn bytes(&self) -> &[u8] {
        // SAFETY: The caller of `rust_content_blocker_create` promises that these bytes stay valid until `release`.
        unsafe { ak::slice_from_raw_parts(self.data, self.length) }
    }
}

impl AsRef<[u8]> for CompiledRules {
    /// The serialized engine.
    fn as_ref(&self) -> &[u8] {
        &self.bytes()[self.serialized_engine_offset..]
    }
}

impl Drop for CompiledRules {
    fn drop(&mut self) {
        // SAFETY: The caller of `rust_content_blocker_create` promises that `release` takes `context`.
        unsafe { (self.release)(self.context) };
    }
}

#[derive(Default)]
struct GenericSelectorListRules {
    always_needed: HashSet<String>,
    by_class: HashMap<String, Vec<String>>,
    by_id: HashMap<String, Vec<String>>,
}

enum SelectorKey {
    Class(String),
    Id(String),
}

/// The bytes as a string, or none where they are not UTF-8.
fn as_str(bytes: ak::Span<'_, u8>) -> Option<&str> {
    std::str::from_utf8(bytes.as_slice()).ok()
}

fn string_to_ffi(string: String) -> ContentBlockerString {
    bytes_to_ffi(string.into_bytes())
}

fn bytes_to_ffi(bytes: Vec<u8>) -> ContentBlockerString {
    if bytes.is_empty() {
        return ContentBlockerString {
            data: std::ptr::null_mut(),
            length: 0,
        };
    }

    let bytes = Box::leak(bytes.into_boxed_slice());
    let data = bytes.as_mut_ptr();
    let length = bytes.len();

    ContentBlockerString { data, length }
}

fn line_looks_like_supported_cosmetic_rule(line: &str) -> bool {
    let line = line.trim_ascii();
    if line.is_empty() || line.starts_with('!') || line.starts_with('[') {
        return false;
    }

    let Some(sharp_index) = line.find('#') else {
        return false;
    };
    let Some(between_sharps_length) = line[sharp_index + 1..].find('#') else {
        return false;
    };

    let mut between_sharps = &line[sharp_index + 1..sharp_index + 1 + between_sharps_length];
    if let Some(rest) = between_sharps.strip_prefix('@') {
        if sharp_index == 0 {
            return false;
        }
        between_sharps = rest;
    }
    if let Some(rest) = between_sharps.strip_prefix('?') {
        between_sharps = rest;
    }

    between_sharps.is_empty()
}

fn for_each_selector_list_item(selector: &str, mut callback: impl FnMut(&str)) {
    let mut start = 0;
    let mut parenthesis_depth: u32 = 0;
    let mut bracket_depth: u32 = 0;
    let mut quote = None;
    let mut escaped = false;

    for (index, character) in selector.char_indices() {
        if escaped {
            escaped = false;
            continue;
        }

        if character == '\\' {
            escaped = true;
            continue;
        }

        if let Some(quote_character) = quote {
            if character == quote_character {
                quote = None;
            }
            continue;
        }

        match character {
            '"' | '\'' => quote = Some(character),
            '(' => parenthesis_depth += 1,
            ')' => parenthesis_depth = parenthesis_depth.saturating_sub(1),
            '[' => bracket_depth += 1,
            ']' => bracket_depth = bracket_depth.saturating_sub(1),
            ',' if parenthesis_depth == 0 && bracket_depth == 0 => {
                callback(&selector[start..index]);
                start = index + character.len_utf8();
            }
            _ => {}
        }
    }

    callback(&selector[start..]);
}

fn selector_key_from_start(selector: &str) -> Option<SelectorKey> {
    let selector = selector.trim_start();
    let marker = selector.chars().next()?;
    if marker != '.' && marker != '#' {
        return None;
    }

    let mut end = marker.len_utf8();
    for (offset, character) in selector[end..].char_indices() {
        if character == '\\' {
            return None;
        }
        if !character.is_alphanumeric() && character != '_' && character != '-' {
            break;
        }
        end = marker.len_utf8() + offset + character.len_utf8();
    }

    if end == marker.len_utf8() {
        return None;
    }

    let key = selector[marker.len_utf8()..end].to_string();
    match marker {
        '.' => Some(SelectorKey::Class(key)),
        '#' => Some(SelectorKey::Id(key)),
        _ => None,
    }
}

impl GenericSelectorListRules {
    fn from_rules(rule_lists: &[&str]) -> Self {
        let mut selector_list_rules = Self::default();

        for line in rule_lists.iter().flat_map(|rules| rules.lines()) {
            let trimmed_line = line.trim();
            if trimmed_line.is_empty() || trimmed_line.starts_with('!') || trimmed_line.starts_with('[') {
                continue;
            }

            let Ok(filter) = adblock::filters::cosmetic::CosmeticFilter::parse(
                trimmed_line,
                false,
                adblock::resources::PermissionMask::default(),
            ) else {
                continue;
            };

            let generic_filter = if filter.has_hostname_constraint() {
                filter.hidden_generic_rule()
            } else {
                Some(filter)
            };

            let Some(generic_filter) = generic_filter else {
                continue;
            };
            let Some(selector) = generic_filter.plain_css_selector() else {
                continue;
            };
            selector_list_rules.add_selector(selector);
        }

        selector_list_rules
    }

    fn from_selector_lists(selector_lists: &str) -> Self {
        let mut selector_list_rules = Self::default();
        for selector in selector_lists.lines() {
            selector_list_rules.add_selector(selector);
        }
        selector_list_rules
    }

    fn selector_lists(&self) -> BTreeSet<&str> {
        self.always_needed
            .iter()
            .chain(self.by_class.values().flatten())
            .chain(self.by_id.values().flatten())
            .map(String::as_str)
            .collect()
    }

    fn add_selector(&mut self, selector: &str) {
        let mut selector_list_item_count = 0;
        let mut has_unkeyable_item = false;
        let mut class_keys = HashSet::new();
        let mut id_keys = HashSet::new();
        for_each_selector_list_item(selector, |selector_list_item| {
            selector_list_item_count += 1;

            match selector_key_from_start(selector_list_item) {
                Some(SelectorKey::Class(class)) => {
                    class_keys.insert(class);
                }
                Some(SelectorKey::Id(id)) => {
                    id_keys.insert(id);
                }
                None => has_unkeyable_item = true,
            }
        });

        if selector_list_item_count < 2 {
            return;
        }

        let selector = selector.to_string();
        if has_unkeyable_item {
            self.always_needed.insert(selector);
            return;
        }

        for class in class_keys {
            self.by_class.entry(class).or_default().push(selector.clone());
        }
        for id in id_keys {
            self.by_id.entry(id).or_default().push(selector.clone());
        }
    }

    fn hidden_selectors(
        &self,
        classes: impl IntoIterator<Item = impl AsRef<str>>,
        ids: impl IntoIterator<Item = impl AsRef<str>>,
        exceptions: &HashSet<String>,
    ) -> Vec<String> {
        let mut selectors: Vec<_> = self
            .always_needed
            .iter()
            .filter(|selector| !exceptions.contains(*selector))
            .cloned()
            .collect();

        for class in classes {
            if let Some(class_selectors) = self.by_class.get(class.as_ref()) {
                selectors.extend(
                    class_selectors
                        .iter()
                        .filter(|selector| !exceptions.contains(*selector))
                        .cloned(),
                );
            }
        }

        for id in ids {
            if let Some(id_selectors) = self.by_id.get(id.as_ref()) {
                selectors.extend(
                    id_selectors
                        .iter()
                        .filter(|selector| !exceptions.contains(*selector))
                        .cloned(),
                );
            }
        }

        selectors
    }

    fn has_hidden_selectors_for_class_or_id(
        &self,
        classes: impl IntoIterator<Item = impl AsRef<str>>,
        ids: impl IntoIterator<Item = impl AsRef<str>>,
        exceptions: &HashSet<String>,
    ) -> bool {
        for class in classes {
            if let Some(class_selectors) = self.by_class.get(class.as_ref())
                && class_selectors.iter().any(|selector| !exceptions.contains(selector))
            {
                return true;
            }
        }

        for id in ids {
            if let Some(id_selectors) = self.by_id.get(id.as_ref())
                && id_selectors.iter().any(|selector| !exceptions.contains(selector))
            {
                return true;
            }
        }

        false
    }
}

/// Whether `text` leaves no string or bracket open, and has no braces, at-keywords, comments or unquoted URLs outside its
/// strings. So, in a style sheet, it can't end the rule that it's part of, or change what the rules after it mean.
fn is_self_contained(text: &str) -> bool {
    let mut open_brackets = Vec::new();
    let mut quote = None;
    // NB: What follows "url(" isn't tokenized as usual: A quote in it needn't start a string.
    let mut name = String::new();
    let mut name_has_escape = false;
    let mut characters = text.chars().peekable();
    while let Some(character) = characters.next() {
        if character == '\\' {
            if characters.next().is_none() {
                return false;
            }
            name_has_escape = true;
            continue;
        }
        if matches!(character, '\n' | '\r' | '\u{c}') {
            return false;
        }
        if quote.is_some() {
            if quote == Some(character) {
                quote = None;
            }
            continue;
        }
        if character.is_ascii_alphanumeric() || matches!(character, '-' | '_') || !character.is_ascii() {
            name.push(character);
            continue;
        }
        if name_has_escape && matches!(character, ' ' | '\t') {
            // NB: A space can be the end of an escape, rather than of the name.
            continue;
        }
        match character {
            '"' | '\'' => quote = Some(character),
            '(' if name_has_escape || name.eq_ignore_ascii_case("url") => return false,
            '(' => open_brackets.push(')'),
            '[' => open_brackets.push(']'),
            ')' | ']' if open_brackets.pop() != Some(character) => return false,
            '{' | '}' | '@' => return false,
            '/' if characters.peek() == Some(&'*') => return false,
            '<' if characters.peek() == Some(&'!') => return false,
            _ => {}
        }
        name.clear();
        name_has_escape = false;
    }
    quote.is_none() && open_brackets.is_empty()
}

/// Whether a style sheet can have a rule with this selector and style from a filter list. Filter lists can restyle an
/// element, but can't make the page load anything.
fn is_cosmetic_rule_allowed(selector: &str, style: &str) -> bool {
    const LOADING_FUNCTIONS: [&str; 4] = ["url(", "src(", "image(", "image-set("];
    // NB: Escapes could spell the name of any function.
    if style.contains('\\') || !is_self_contained(selector) || !is_self_contained(style) {
        return false;
    }
    // The page's own style can use a custom property in a function that loads what a string names.
    // A value can have semicolons of its own, so a string anywhere in the style counts.
    let sets_custom_property = style.split(';').any(|part| part.trim_start().starts_with("--"));
    if sets_custom_property && style.contains(['"', '\'']) {
        return false;
    }
    let style = style.to_ascii_lowercase();
    !LOADING_FUNCTIONS.iter().any(|function| style.contains(function))
}

fn cosmetic_css_for_url(engine: &ContentBlockerEngine, url: &str, classes: &[&str], ids: &[&str]) -> String {
    let resources = engine.url_cosmetic_resources(url);
    let mut selectors = resources.hide_selectors.clone();

    if !resources.generichide {
        selectors.extend(engine.engine.hidden_class_id_selectors(
            classes.iter().copied(),
            ids.iter().copied(),
            &resources.exceptions,
        ));
        selectors.extend(engine.generic_selector_list_rules.hidden_selectors(
            classes.iter().copied(),
            ids.iter().copied(),
            &resources.exceptions,
        ));
    }

    let mut selector_styles: Vec<_> = selectors
        .into_iter()
        .map(|selector| (selector, "display: none !important".to_string()))
        .collect();

    for action in &resources.procedural_actions {
        let Ok(filter) = serde_json::from_str::<adblock::cosmetic_filter_cache::ProceduralOrActionFilter>(action)
        else {
            continue;
        };
        if let Some((selector, style)) = filter.as_css() {
            selector_styles.push((selector, style));
        }
    }

    selector_styles.retain(|(selector, style)| is_cosmetic_rule_allowed(selector, style));
    selector_styles.sort_unstable();
    selector_styles.dedup();

    let mut css = String::new();
    for (selector, style) in selector_styles {
        css.push_str(&selector);
        css.push_str(" { ");
        css.push_str(&style);
        if !style.trim_end().ends_with(';') {
            css.push(';');
        }
        css.push_str(" }\n");
    }
    css
}

fn has_generic_cosmetic_selectors_for_url(
    engine: &ContentBlockerEngine,
    url: &str,
    classes: &[&str],
    ids: &[&str],
) -> bool {
    let resources = engine.url_cosmetic_resources(url);
    if resources.generichide {
        return false;
    }

    !engine
        .engine
        .hidden_class_id_selectors(classes.iter().copied(), ids.iter().copied(), &resources.exceptions)
        .is_empty()
        || engine.generic_selector_list_rules.has_hidden_selectors_for_class_or_id(
            classes.iter().copied(),
            ids.iter().copied(),
            &resources.exceptions,
        )
}

fn redirect_resources() -> [Resource; 6] {
    fn resource(name: &str, aliases: &[&str], mime: MimeType, content: &str) -> Resource {
        Resource {
            name: name.to_owned(),
            aliases: aliases.iter().map(|alias| (*alias).to_owned()).collect(),
            kind: ResourceType::Mime(mime),
            content: content.to_owned(),
            dependencies: Vec::new(),
            permission: Default::default(),
        }
    }

    const TRANSPARENT_GIF: &str = "R0lGODlhAQABAIAAAP///wAAACH5BAEAAAAALAAAAAABAAEAAAICRAEAOw==";
    [
        resource(
            "noop.js",
            &["noopjs", "abp-resource:blank-js"],
            MimeType::ApplicationJavascript,
            "",
        ),
        resource("noop.txt", &["nooptext"], MimeType::TextPlain, ""),
        resource("noop.html", &["noopframe"], MimeType::TextHtml, ""),
        resource("noop.css", &[], MimeType::TextCss, ""),
        resource("empty", &[], MimeType::TextPlain, ""),
        resource("1x1.gif", &["1x1-transparent.gif"], MimeType::ImageGif, TRANSPARENT_GIF),
    ]
}

/// Whether the rule adds a policy to a page that has the page's violations reported somewhere. Filter lists can restrict
/// what a page does, but can't have reports about it sent.
fn adds_policy_with_reports(line: &str) -> bool {
    // OPTIMIZATION: Few rules add a policy, and parsing every rule twice is expensive.
    if !line.contains("csp") {
        return false;
    }
    let Ok(ParsedLine::Network(filter)) = parse_filter(line, false, ParseOptions::default()) else {
        return false;
    };
    filter.is_csp()
        && filter.modifier_option.is_some_and(|policies| {
            policies
                .split([',', ';'])
                .filter_map(|directive| directive.split_ascii_whitespace().next())
                .any(|name| name.eq_ignore_ascii_case("report-uri") || name.eq_ignore_ascii_case("report-to"))
        })
}

/// personal: the permission that uBlock Origin's trusted scriptlets need, which only its own lists have.
const UBO_TRUSTED: adblock::resources::PermissionMask = adblock::resources::PermissionMask::from_bits(1);

/// personal: the first line that Roqu writes before the rules, "! roqu:layout <trusted> <resources>": the rules start
/// with `trusted` bytes of uBlock Origin's lists, and end with `resources` bytes of scriptlet resources (JSON). As only
/// the first line counts, a list can't make itself trusted.
const LAYOUT_PREFIX: &str = "! roqu:layout ";

/// The rules of the trusted lists, the other rules, and the scriptlet resources (empty where there are none).
fn split_layout(rules: &str) -> (&str, &str, &str) {
    let untouched = ("", rules, "");
    let Some(rest) = rules.strip_prefix(LAYOUT_PREFIX) else {
        return untouched;
    };
    let Some((line, body)) = rest.split_once('\n') else {
        return untouched;
    };
    let mut lengths = line.split(' ').map(|length| length.parse::<usize>().ok());
    let (Some(Some(trusted_length)), Some(Some(resources_length)), None) =
        (lengths.next(), lengths.next(), lengths.next())
    else {
        return untouched;
    };
    let Some(resources_start) = body.len().checked_sub(resources_length) else {
        return untouched;
    };
    match (
        body.get(..trusted_length),
        body.get(trusted_length..resources_start),
        body.get(resources_start..),
    ) {
        (Some(trusted), Some(other), Some(resources)) if trusted_length <= resources_start => {
            (trusted, other, resources)
        }
        _ => untouched,
    }
}

/// personal: what uBlock Origin's `!#if` directives may ask for that holds here. Roqu runs uBO's scriptlets like uBO
/// does in Chromium, but has no HTML filtering, no `$replace` and no IP address matching. Every other token is false,
/// as in uBO.
const PREPROCESSOR_TRUE_TOKENS: &[&str] = &["ext_ublock", "env_chromium", "cap_user_stylesheet"];

/// One `!#if` token, maybe negated with `!`.
fn preprocessor_token_holds(token: &str) -> bool {
    match token.strip_prefix('!') {
        Some(token) => !PREPROCESSOR_TRUE_TOKENS.contains(&token),
        None => PREPROCESSOR_TRUE_TOKENS.contains(&token),
    }
}

/// An `!#if` condition: tokens joined by `&&` and `||`, evaluated left to right like uBO does, in optional outer
/// parentheses. Anything malformed is false.
fn preprocessor_condition_holds(condition: &str) -> bool {
    let condition = condition.trim();
    let condition = condition
        .strip_prefix('(')
        .and_then(|inner| inner.strip_suffix(')'))
        .unwrap_or(condition);
    let mut words = condition.split_whitespace();
    let Some(first) = words.next() else {
        return false;
    };
    if first.starts_with("&&") || first.starts_with("||") {
        return false;
    }
    let mut result = preprocessor_token_holds(first);
    while let Some(operator) = words.next() {
        let Some(token) = words.next() else {
            return false;
        };
        let holds = preprocessor_token_holds(token);
        result = match operator {
            "&&" => result && holds,
            "||" => result || holds,
            _ => return false,
        };
    }
    result
}

/// personal: `rules` without the lines that uBlock Origin's `!#if` / `!#else` / `!#endif` directives leave out here.
/// adblock-rust doesn't know them and would load every branch at once: the rules for Firefox, Safari, mobile and uBO
/// Lite next to the ones meant for a Chromium. A list's title line starts afresh, so an unclosed `!#if` in one list
/// can't hide the lists after it.
fn preprocess_rules(rules: &str) -> String {
    // One entry per open `!#if`: whether its lines are kept, given the blocks around it.
    let mut open: Vec<bool> = Vec::new();
    let mut kept = String::with_capacity(rules.len());
    for line in rules.split_inclusive('\n') {
        let directive = line.trim_end();
        if let Some(condition) = directive.strip_prefix("!#if ") {
            let outer = open.last().copied().unwrap_or(true);
            open.push(outer && preprocessor_condition_holds(condition));
            continue;
        }
        if directive == "!#else" {
            if let Some(branch) = open.pop() {
                let outer = open.last().copied().unwrap_or(true);
                open.push(outer && !branch);
            }
            continue;
        }
        if directive == "!#endif" {
            open.pop();
            continue;
        }
        if directive.starts_with("! Title:") || directive.starts_with("[Adblock") {
            open.clear();
        }
        if open.last().copied().unwrap_or(true) {
            kept.push_str(line);
        }
    }
    kept
}

fn network_and_cosmetic_filters(trusted_rules: &str, rules: &str) -> FilterSet {
    let mut filter_set = FilterSet::new(false);
    for (rules, permissions) in [(trusted_rules, UBO_TRUSTED), (rules, Default::default())] {
        let mut allowed_rules = String::with_capacity(rules.len());
        for line in rules.lines().filter(|line| !adds_policy_with_reports(line)) {
            allowed_rules.push_str(line);
            allowed_rules.push('\n');
        }
        filter_set.add_filter_list(
            allowed_rules,
            ParseOptions {
                permissions,
                ..Default::default()
            },
        );
    }
    filter_set
}

/// personal: the scriptlets in `resources` (JSON), or none where it is empty.
fn scriptlet_resources(resources: &str) -> Vec<Resource> {
    if resources.is_empty() {
        return Vec::new();
    }
    serde_json::from_str(resources).unwrap_or_else(|error| {
        eprintln!("Content blocker: unusable scriptlet resources: {error}");
        Vec::new()
    })
}

/// The compiled form of `rules`, which C++ frees with `rust_content_blocker_free_string`. Empty where the rules are not
/// UTF-8.
#[unsafe(no_mangle)]
pub extern "C" fn rust_content_blocker_compile(rules: ak::Span<'_, u8>) -> ContentBlockerString {
    abort_on_panic(|| {
        let Some(rules) = as_str(rules) else {
            return ContentBlockerString::default();
        };

        let (trusted_rules, rules, resources) = split_layout(rules);
        let (trusted_rules, rules) = (preprocess_rules(trusted_rules), preprocess_rules(rules));
        let (trusted_rules, rules) = (trusted_rules.as_str(), rules.as_str());

        let generic_selector_list_rules = GenericSelectorListRules::from_rules(&[trusted_rules, rules]);
        let mut selector_lists = String::new();
        for selector in generic_selector_list_rules.selector_lists() {
            selector_lists.push_str(selector);
            selector_lists.push('\n');
        }
        let Ok(selector_lists_length) = u32::try_from(selector_lists.len()) else {
            return ContentBlockerString::default();
        };
        let Ok(resources_length) = u32::try_from(resources.len()) else {
            return ContentBlockerString::default();
        };
        let Some(serialized_engine_offset) = serialized_engine_offset(selector_lists.len(), resources.len()) else {
            return ContentBlockerString::default();
        };

        let filter_set = network_and_cosmetic_filters(trusted_rules, rules);
        let serialized_engine = adblock::engine::Engine::new_with_filter_set(filter_set).serialize();

        let mut compiled_rules = Vec::with_capacity(serialized_engine_offset + serialized_engine.len());
        let has_cosmetic_rules = [trusted_rules, rules]
            .iter()
            .flat_map(|rules| rules.split('\n'))
            .any(line_looks_like_supported_cosmetic_rule);
        compiled_rules.extend_from_slice(&[u8::from(has_cosmetic_rules), 0, 0, 0]);
        compiled_rules.extend_from_slice(&selector_lists_length.to_le_bytes());
        compiled_rules.extend_from_slice(&resources_length.to_le_bytes());
        compiled_rules.extend_from_slice(&[0; 4]);
        compiled_rules.extend_from_slice(selector_lists.as_bytes());
        compiled_rules.extend_from_slice(resources.as_bytes());
        compiled_rules.resize(serialized_engine_offset, 0);
        compiled_rules.extend_from_slice(&serialized_engine);
        bytes_to_ffi(compiled_rules)
    })
}

/// An engine that reads the compiled rules in place, which C++ frees with `rust_content_blocker_free`, or null where the
/// compiled rules are not valid. Calls `release` with `context` when it no longer reads the compiled rules, which is
/// before it returns where it returns null.
///
/// # Safety
/// - `data` must be valid for reads of `length` bytes, and aligned to 8 bytes
/// - those bytes must not change, and must stay valid until `release` is called with `context`
/// - any thread must be able to call `release`
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rust_content_blocker_create(
    data: *const u8,
    length: usize,
    context: *mut c_void,
    release: unsafe extern "C" fn(*mut c_void),
) -> *mut ContentBlockerEngine {
    abort_on_panic(|| {
        let mut compiled_rules = CompiledRules {
            data,
            length,
            serialized_engine_offset: 0,
            context,
            release,
        };
        assert!(data.addr().is_multiple_of(SERIALIZED_ENGINE_ALIGNMENT));

        let bytes = compiled_rules.bytes();
        let Some((header, rest)) = bytes.split_at_checked(COMPILED_RULES_HEADER_LENGTH) else {
            return std::ptr::null_mut();
        };
        let has_cosmetic_rules = header[0] != 0;
        let selector_lists_length = u32::from_le_bytes([header[4], header[5], header[6], header[7]]) as usize;
        let resources_length = u32::from_le_bytes([header[8], header[9], header[10], header[11]]) as usize;
        let Some(selector_lists) = rest
            .get(..selector_lists_length)
            .and_then(|bytes| std::str::from_utf8(bytes).ok())
        else {
            return std::ptr::null_mut();
        };
        let Some(resources) = rest[selector_lists_length..]
            .get(..resources_length)
            .and_then(|bytes| std::str::from_utf8(bytes).ok())
            .map(scriptlet_resources)
        else {
            return std::ptr::null_mut();
        };
        let generic_selector_list_rules = GenericSelectorListRules::from_selector_lists(selector_lists);
        let Some(serialized_engine_offset) = serialized_engine_offset(selector_lists_length, resources_length) else {
            return std::ptr::null_mut();
        };
        if serialized_engine_offset > length {
            return std::ptr::null_mut();
        }
        compiled_rules.serialized_engine_offset = serialized_engine_offset;

        let mut engine = adblock::engine::Engine::default();
        // SAFETY: The caller promises that the compiled rules do not change while the engine reads them.
        if unsafe { engine.deserialize_from_owner(compiled_rules) }.is_err() {
            return std::ptr::null_mut();
        }
        engine.use_resources(redirect_resources().into_iter().chain(resources));
        Box::into_raw(Box::new(ContentBlockerEngine {
            engine,
            generic_selector_list_rules,
            has_cosmetic_rules,
            cosmetic_resources_cache: Mutex::default(),
        }))
    })
}

#[unsafe(no_mangle)]
pub extern "C" fn rust_content_blocker_has_cosmetic_rules(engine: Option<&ContentBlockerEngine>) -> bool {
    abort_on_panic(|| engine.is_some_and(|engine| engine.has_cosmetic_rules))
}

/// # Safety
/// - `engine` must be null or a valid pointer returned by `rust_content_blocker_create`
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rust_content_blocker_free(engine: *mut ContentBlockerEngine) {
    abort_on_panic(|| {
        if !engine.is_null() {
            drop(unsafe { Box::from_raw(engine) });
        }
    });
}

#[repr(C)]
#[derive(Default)]
pub struct ContentBlockerResult {
    blocked: bool,
    rewritten_url: ContentBlockerString,
    redirect: ContentBlockerString,
}

fn network_request(
    url: ak::Span<'_, u8>,
    source_url: ak::Span<'_, u8>,
    request_type: ak::Span<'_, u8>,
    method: ak::Span<'_, u8>,
) -> Option<adblock::request::Request> {
    adblock::request::Request::new(
        as_str(url)?,
        as_str(source_url)?,
        as_str(request_type)?,
        as_str(method)?,
    )
    .ok()
}

#[unsafe(no_mangle)]
pub extern "C" fn rust_content_blocker_csp_directives(
    engine: Option<&ContentBlockerEngine>,
    url: ak::Span<'_, u8>,
    source_url: ak::Span<'_, u8>,
    request_type: ak::Span<'_, u8>,
    method: ak::Span<'_, u8>,
) -> ContentBlockerString {
    abort_on_panic(|| {
        let Some(engine) = engine else {
            return ContentBlockerString::default();
        };
        let Some(request) = network_request(url, source_url, request_type, method) else {
            return ContentBlockerString::default();
        };
        string_to_ffi(engine.engine.get_csp_directives(&request).unwrap_or_default())
    })
}

#[unsafe(no_mangle)]
pub extern "C" fn rust_content_blocker_check(
    engine: Option<&ContentBlockerEngine>,
    url: ak::Span<'_, u8>,
    source_url: ak::Span<'_, u8>,
    request_type: ak::Span<'_, u8>,
    method: ak::Span<'_, u8>,
) -> ContentBlockerResult {
    abort_on_panic(|| {
        let Some(engine) = engine else {
            return ContentBlockerResult::default();
        };
        let Some(request) = network_request(url, source_url, request_type, method) else {
            return ContentBlockerResult::default();
        };

        let result = engine.engine.check_network_request(&request);
        if result.should_block() {
            ContentBlockerResult {
                blocked: true,
                redirect: string_to_ffi(result.redirect.unwrap_or_default()),
                ..Default::default()
            }
        } else {
            ContentBlockerResult {
                rewritten_url: string_to_ffi(result.rewritten_url.unwrap_or_default()),
                ..Default::default()
            }
        }
    })
}

/// C++ frees the returned string with `rust_content_blocker_free_string`.
#[unsafe(no_mangle)]
pub extern "C" fn rust_content_blocker_cosmetic_css(
    engine: Option<&ContentBlockerEngine>,
    url: ak::Span<'_, u8>,
    classes: ak::Span<'_, u8>,
    ids: ak::Span<'_, u8>,
) -> ContentBlockerString {
    abort_on_panic(|| {
        let Some(engine) = engine else {
            return string_to_ffi(String::new());
        };
        let Some(url) = as_str(url) else {
            return string_to_ffi(String::new());
        };
        let Some(classes) = as_str(classes) else {
            return string_to_ffi(String::new());
        };
        let Some(ids) = as_str(ids) else {
            return string_to_ffi(String::new());
        };

        let classes: Vec<_> = classes.lines().collect();
        let ids: Vec<_> = ids.lines().collect();
        string_to_ffi(cosmetic_css_for_url(engine, url, &classes, &ids))
    })
}

#[unsafe(no_mangle)]
pub extern "C" fn rust_content_blocker_has_generic_cosmetic_selectors(
    engine: Option<&ContentBlockerEngine>,
    url: ak::Span<'_, u8>,
    classes: ak::Span<'_, u8>,
    ids: ak::Span<'_, u8>,
) -> bool {
    abort_on_panic(|| {
        let Some(engine) = engine else {
            return false;
        };
        let Some(url) = as_str(url) else {
            return false;
        };
        let Some(classes) = as_str(classes) else {
            return false;
        };
        let Some(ids) = as_str(ids) else {
            return false;
        };

        let classes: Vec<_> = classes.lines().collect();
        let ids: Vec<_> = ids.lines().collect();
        has_generic_cosmetic_selectors_for_url(engine, url, &classes, &ids)
    })
}

/// personal: uBlock Origin's scriptlets expect the `scriptletGlobals` that its own injection declares around them. In a
/// function of their own, they also leave no globals behind that the page could find.
fn wrap_injected_script(script: String) -> String {
    if script.is_empty() {
        return script;
    }
    format!("(function() {{\nconst scriptletGlobals = {{}};\n{script}\n}})();\n")
}

/// personal: the scriptlets that the filters inject into the page at `url`, as one script, or an empty string.
/// C++ frees the returned string with `rust_content_blocker_free_string`.
#[unsafe(no_mangle)]
pub extern "C" fn rust_content_blocker_injected_script(
    engine: Option<&ContentBlockerEngine>,
    url: ak::Span<'_, u8>,
) -> ContentBlockerString {
    abort_on_panic(|| {
        let (Some(engine), Some(url)) = (engine, as_str(url)) else {
            return string_to_ffi(String::new());
        };
        string_to_ffi(wrap_injected_script(
            engine.url_cosmetic_resources(url).injected_script.clone(),
        ))
    })
}

/// # Safety
/// - `data` and `length` must match a string returned by the content blocker
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rust_content_blocker_free_string(data: *mut u8, length: usize) {
    abort_on_panic(|| {
        if !data.is_null() {
            drop(unsafe { Box::from_raw(std::ptr::slice_from_raw_parts_mut(data, length)) });
        }
    });
}

#[cfg(test)]
mod tests {
    use super::*;
    use adblock::engine::Engine;
    use adblock::request::Request;

    #[test]
    fn cosmetic_rules_stay_within_their_own_rule() {
        for (selector, allowed) in [
            ("#a > .b, c::before", true),
            (r#"a[title="}{ /* ( "]:not([href='"'])"#, true),
            (r"#a\{b", true),
            ("a[href*='@']", true),
            (r"a\@b", true),
            ("a { color: red } b", false),
            (r#"@import "style.css"; a"#, false),
            ("a[style*='url(']:not(.b)", true),
            (r".a\:b:not(.c\(d)", true),
            (r#"a:is(url(b"){} c{}"))"#, false),
            (r#"a:is(URL(b"){} c{}"))"#, false),
            (r#"a:is(u\72 l(b"){} c{}"))"#, false),
            (r#"<!--url(b"){} c{}")"#, false),
            ("a /* b", false),
            ("a:not(.b", false),
            ("a[b]]", false),
            ("a[b)", false),
            (r#"a[b="c]"#, false),
            (r"a\", false),
        ] {
            assert_eq!(is_cosmetic_rule_allowed(selector, "color: red"), allowed, "{selector}");
        }
    }

    #[test]
    fn cosmetic_rules_do_not_set_custom_properties_to_strings() {
        for (style, allowed) in [
            ("--width: 0 !important", true),
            ("content: 'text'", true),
            ("width: var(--width, 0)", true),
            ("--image: 'image.png'", false),
            ("color: red;\t--image: \"image.png\" 1x", false),
            ("color: red; --image: 1x, 'image.png'; width: 0", false),
            ("--image: if(media(print): 1; else: 'image.png')", false),
        ] {
            assert_eq!(is_cosmetic_rule_allowed("a", style), allowed, "{style}");
        }
    }

    #[test]
    fn rules_cannot_add_policies_with_reports() {
        for (rule, adds_reports) in [
            ("||example.com^$csp=script-src 'none'", false),
            ("||example.com^$csp=report-uri https://example.org/", true),
            (
                "||example.com^$csp=script-src 'none'; report-uri https://example.org/",
                true,
            ),
            ("||example.com^$csp=script-src 'none';REPORT-TO group", true),
            ("||example.com^$csp=script-src 'none';\treport-uri\t/reports", true),
            (
                "||example.com^$third-party,csp=img-src 'none'; report-to group,domain=example.net",
                true,
            ),
            ("  ||example.com^$csp=report-uri /reports  ", true),
            ("@@||example.com^$csp=report-uri /reports", true),
            ("||example.com^$csp=script-src report-uri.example.org", false),
            ("||example.com^$csp=script-src 'report-sample'", false),
            ("||example.com/csp/report-uri^", false),
            ("||example.com^$csp", false),
            ("example.com###csp-report-uri", false),
        ] {
            assert_eq!(adds_policy_with_reports(rule), adds_reports, "{rule}");
        }
    }

    #[test]
    fn redirect_resource_names_and_mime_types() {
        for (name, mime) in [
            ("noopjs", "application/javascript"),
            ("noopframe", "text/html"),
            ("nooptext", "text/plain"),
            ("empty", "text/plain"),
            ("noop.css", "text/css"),
            ("1x1-transparent.gif", "image/gif"),
        ] {
            let mut filters = FilterSet::new(false);
            filters.add_filter_list(format!("||example.com^$xhr,redirect={name}"), Default::default());
            let mut engine = Engine::new_with_filter_set(filters);
            engine.use_resources(redirect_resources());
            let request =
                Request::new("https://example.com/", "https://example.com/", "xmlhttprequest", "GET").unwrap();
            let result = engine.check_network_request(&request);
            assert!(result.should_block());
            let data = result.redirect.unwrap();
            let body = data.strip_prefix(&format!("data:{mime};base64,")).unwrap();
            assert_eq!(body.is_empty(), mime != "image/gif");
        }
    }

    fn ffi_string(string: ContentBlockerString) -> String {
        if string.data.is_null() {
            return String::new();
        }
        // SAFETY: The string came from string_to_ffi.
        String::from_utf8(
            unsafe { Box::from_raw(std::ptr::slice_from_raw_parts_mut(string.data, string.length)) }.into_vec(),
        )
        .unwrap()
    }

    /// An engine that reads the compiled form of `rules`, as every process does.
    fn engine_for(rules: &str) -> *mut ContentBlockerEngine {
        unsafe extern "C" fn release(_: *mut c_void) {}
        let compiled = rust_content_blocker_compile(ak::Span::new(rules.as_bytes()));
        // NB: The engine wants its data aligned to 8 bytes. The test never frees it.
        let aligned = vec![0_u64; compiled.length.div_ceil(8)]
            .leak()
            .as_mut_ptr()
            .cast::<u8>();
        // SAFETY: Both are valid for this many bytes, and the compiled rules are never freed or changed.
        unsafe {
            std::ptr::copy_nonoverlapping(compiled.data, aligned, compiled.length);
            rust_content_blocker_create(aligned, compiled.length, std::ptr::null_mut(), release)
        }
    }

    #[test]
    fn splits_the_layout() {
        assert_eq!(
            split_layout("! roqu:layout 4 2\nabc\ndef\n[]"),
            ("abc\n", "def\n", "[]")
        );
        assert_eq!(split_layout("! roqu:layout 0 0\nrules"), ("", "rules", ""));
        // Without the first line, or with lengths that don't fit, nothing is trusted.
        assert_eq!(
            split_layout("abc\n! roqu:layout 1 0\n"),
            ("", "abc\n! roqu:layout 1 0\n", "")
        );
        assert_eq!(
            split_layout("! roqu:layout 9 0\nabc"),
            ("", "! roqu:layout 9 0\nabc", "")
        );
        assert_eq!(
            split_layout("! roqu:layout 2 2\nabc"),
            ("", "! roqu:layout 2 2\nabc", "")
        );
    }

    #[test]
    fn injects_trusted_scriptlets_only_from_trusted_lists() {
        let resources = r#"[{"name":"trusted-demo.js","kind":{"mime":"application/javascript"},"content":"ZnVuY3Rpb24gdHJ1c3RlZERlbW8oKXt9","permission":1},{"name":"demo.js","kind":{"mime":"application/javascript"},"content":"ZnVuY3Rpb24gZGVtbygpe30="}]"#;
        let trusted = "a.example##+js(trusted-demo)\n";
        let other = "b.example##+js(trusted-demo)\nc.example##+js(demo)\n";
        let rules = format!(
            "! roqu:layout {} {}\n{trusted}{other}{resources}",
            trusted.len(),
            resources.len()
        );
        let engine = engine_for(&rules);
        let script = |url: &str| {
            // SAFETY: The engine was just created.
            ffi_string(rust_content_blocker_injected_script(
                unsafe { engine.as_ref() },
                ak::Span::new(url.as_bytes()),
            ))
        };
        assert!(script("https://a.example/").contains("trustedDemo"));
        assert!(!script("https://b.example/").contains("trustedDemo"));
        assert!(script("https://c.example/").contains("function demo"));
        assert!(script("https://c.example/").starts_with("(function() {\nconst scriptletGlobals = {};"));
        assert!(script("https://d.example/").is_empty());
        // SAFETY: The engine was created above.
        unsafe { rust_content_blocker_free(engine) };
    }

    #[test]
    fn cosmetic_resources_are_cached_per_url() {
        let engine = engine_for("a.example##.ad-a\nb.example##.ad-b\n");
        // SAFETY: The engine was just created.
        let engine = unsafe { engine.as_ref() };
        let css = |url: &str| {
            ffi_string(rust_content_blocker_cosmetic_css(
                engine,
                ak::Span::new(url.as_bytes()),
                ak::Span::new(b""),
                ak::Span::new(b""),
            ))
        };
        // More URLs than the cache holds, twice over, each still with its own rules.
        for round in 0..2 {
            for index in 0..COSMETIC_RESOURCES_CACHE_SIZE + 5 {
                let a = css(&format!("https://a.example/{round}/{index}"));
                let b = css(&format!("https://b.example/{round}/{index}"));
                assert!(a.contains(".ad-a") && !a.contains(".ad-b"), "{a}");
                assert!(b.contains(".ad-b") && !b.contains(".ad-a"), "{b}");
            }
        }
        assert!(engine.unwrap().cosmetic_resources_cache.lock().unwrap().len() <= COSMETIC_RESOURCES_CACHE_SIZE);
    }

    #[test]
    fn preprocesses_ubo_directives() {
        let rules = "a\n!#if env_firefox\nfirefox\n!#else\nnot-firefox\n!#endif\n!#if !cap_html_filtering\nno-html\n!#endif\n!#if env_chromium && !env_mobile\nchromium-desktop\n!#if ext_ubol\nubol\n!#endif\n!#endif\n!#if (env_safari || env_chromium)\nsafari-or-chromium\n!#endif\n!#if env_mobile\n!#if env_chromium\nmobile-chromium\n!#else\nmobile-other\n!#endif\n!#endif\nz\n";
        assert_eq!(
            preprocess_rules(rules),
            "a\nnot-firefox\nno-html\nchromium-desktop\nsafari-or-chromium\nz\n"
        );
        // An unclosed block ends with its list.
        assert_eq!(
            preprocess_rules("!#if env_firefox\nx\n! Title: Next\ny\n"),
            "! Title: Next\ny\n"
        );
        assert_eq!(preprocess_rules("!#if || env_chromium\nx\n!#endif\nrest"), "rest");
    }
}
