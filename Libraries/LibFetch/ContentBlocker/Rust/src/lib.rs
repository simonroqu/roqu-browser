/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#[cfg(feature = "allocator")]
extern crate ladybird_allocator;

#[path = "../../../../RustDemangle.rs"]
mod rust_demangle;

#[path = "../../../../RustPanic.rs"]
mod rust_panic;

use crate::rust_panic::abort_on_panic;
use std::collections::HashMap;
use std::collections::HashSet;

#[repr(C)]
pub struct ContentBlockerString {
    data: *mut u8,
    length: usize,
}

pub struct ContentBlockerEngine {
    engine: adblock::engine::Engine,
    generic_selector_list_rules: GenericSelectorListRules,
    // personal: kept for `serialize_engine`, as the engine's own serialization leaves its resources out.
    resources: String,
    has_cosmetic_rules: bool,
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

    /// Every selector list that `add_selector` kept, each once.
    fn selectors(&self) -> HashSet<&str> {
        self.always_needed
            .iter()
            .chain(self.by_class.values().flatten())
            .chain(self.by_id.values().flatten())
            .map(String::as_str)
            .collect()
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

fn cosmetic_css_for_url(engine: &ContentBlockerEngine, url: &str, classes: &[&str], ids: &[&str]) -> String {
    let resources = engine.engine.url_cosmetic_resources(url);
    let mut selectors = resources.hide_selectors;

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

    for action in resources.procedural_actions {
        let Ok(filter) = serde_json::from_str::<adblock::cosmetic_filter_cache::ProceduralOrActionFilter>(&action)
        else {
            continue;
        };
        if let Some((selector, style)) = filter.as_css() {
            selector_styles.push((selector, style));
        }
    }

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
    let resources = engine.engine.url_cosmetic_resources(url);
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

/// Whether a filter line is an element hiding rule (`##`, `#@#`, `#?#` or `#@?#`) that a style sheet can carry out.
fn looks_like_supported_cosmetic_rule(line: &str) -> bool {
    let line = line.trim();
    if line.is_empty() || line.starts_with('!') || line.starts_with('[') {
        return false;
    }
    let Some(sharp) = line.find('#') else {
        return false;
    };
    let after_sharp = &line[sharp + 1..];
    let Some(second_sharp) = after_sharp.find('#') else {
        return false;
    };
    let mut between_sharps = &after_sharp[..second_sharp];
    if let Some(rest) = between_sharps.strip_prefix('@') {
        if sharp == 0 {
            return false;
        }
        between_sharps = rest;
    }
    between_sharps.strip_prefix('?').unwrap_or(between_sharps).is_empty()
}

/// personal: how an engine that `serialize_engine` wrote starts. Rules are text, which never starts with a NUL byte.
const SERIALIZED_ENGINE_MAGIC: &[u8] = b"\0roqu:content-blocker-engine 1\n";

/// personal: the engine as bytes that `deserialize_engine` loads far faster than the rules can be parsed again, so that
/// the UI process parses the rules once and every WebContent process loads the result. The layout: the magic, one byte
/// for `has_cosmetic_rules`, then the engine's own serialization and the generic selector lists (one per line), each
/// after its length as a little-endian u64, then the scriptlet resources (JSON) up to the end.
fn serialize_engine(engine: &ContentBlockerEngine) -> Vec<u8> {
    let engine_data = engine.engine.serialize();
    let selectors = engine
        .generic_selector_list_rules
        .selectors()
        .into_iter()
        .collect::<Vec<_>>()
        .join("\n");
    let mut bytes = Vec::with_capacity(
        SERIALIZED_ENGINE_MAGIC.len() + 1 + 16 + engine_data.len() + selectors.len() + engine.resources.len(),
    );
    bytes.extend_from_slice(SERIALIZED_ENGINE_MAGIC);
    bytes.push(u8::from(engine.has_cosmetic_rules));
    for part in [engine_data.as_slice(), selectors.as_bytes()] {
        bytes.extend_from_slice(&(part.len() as u64).to_le_bytes());
        bytes.extend_from_slice(part);
    }
    bytes.extend_from_slice(engine.resources.as_bytes());
    bytes
}

/// The part at the start of `rest` after its length, which it takes off `rest`.
fn take_serialized_part<'a>(rest: &mut &'a [u8]) -> Option<&'a [u8]> {
    let (length, after_length) = rest.split_first_chunk::<8>()?;
    let length = usize::try_from(u64::from_le_bytes(*length)).ok()?;
    let (part, after_part) = after_length.split_at_checked(length)?;
    *rest = after_part;
    Some(part)
}

/// The engine that `serialize_engine` wrote into `bytes`, or none where they hold something else or are damaged.
fn deserialize_engine(bytes: &[u8]) -> Option<ContentBlockerEngine> {
    let rest = bytes.strip_prefix(SERIALIZED_ENGINE_MAGIC)?;
    let (&has_cosmetic_rules, mut rest) = rest.split_first()?;
    let engine_data = take_serialized_part(&mut rest)?;
    let selectors = std::str::from_utf8(take_serialized_part(&mut rest)?).ok()?;
    let resources = std::str::from_utf8(rest).ok()?;

    let mut engine = adblock::engine::Engine::default();
    engine.deserialize(engine_data).ok()?;
    use_scriptlet_resources(&mut engine, resources);
    let mut generic_selector_list_rules = GenericSelectorListRules::default();
    for selector in selectors.lines() {
        generic_selector_list_rules.add_selector(selector);
    }
    Some(ContentBlockerEngine {
        engine,
        generic_selector_list_rules,
        resources: resources.to_string(),
        has_cosmetic_rules: has_cosmetic_rules != 0,
    })
}

fn use_scriptlet_resources(engine: &mut adblock::engine::Engine, resources: &str) {
    if resources.is_empty() {
        return;
    }
    match serde_json::from_str::<Vec<adblock::resources::Resource>>(resources) {
        Ok(resources) => engine.use_resources(resources),
        Err(error) => eprintln!("Content blocker: unusable scriptlet resources: {error}"),
    }
}

/// An engine for `rules`, which C++ frees with `rust_content_blocker_free`, or null where the rules are not UTF-8. The
/// rules may also be an engine that `rust_content_blocker_serialize` wrote, which is null where it is damaged.
#[unsafe(no_mangle)]
pub extern "C" fn rust_content_blocker_create(rules: ak::Span<'_, u8>) -> *mut ContentBlockerEngine {
    abort_on_panic(|| {
        if rules.as_slice().starts_with(SERIALIZED_ENGINE_MAGIC) {
            return deserialize_engine(rules.as_slice())
                .map_or(std::ptr::null_mut(), |engine| Box::into_raw(Box::new(engine)));
        }
        let Some(rules) = as_str(rules) else {
            return std::ptr::null_mut();
        };
        let (trusted_rules, rules, resources) = split_layout(rules);
        let (trusted_rules, rules) = (preprocess_rules(trusted_rules), preprocess_rules(rules));

        let mut filter_set = adblock::lists::FilterSet::new(false);
        filter_set.add_filter_list(
            trusted_rules.clone(),
            adblock::lists::ParseOptions {
                permissions: UBO_TRUSTED,
                ..Default::default()
            },
        );
        filter_set.add_filter_list(rules.clone(), adblock::lists::ParseOptions::default());
        let mut engine = adblock::engine::Engine::new_with_filter_set(filter_set);
        use_scriptlet_resources(&mut engine, resources);
        let generic_selector_list_rules = GenericSelectorListRules::from_rules(&[&trusted_rules, &rules]);
        let has_cosmetic_rules = [&trusted_rules, &rules]
            .iter()
            .flat_map(|rules| rules.lines())
            .any(looks_like_supported_cosmetic_rule);
        let engine = ContentBlockerEngine {
            engine,
            generic_selector_list_rules,
            resources: resources.to_string(),
            has_cosmetic_rules,
        };
        Box::into_raw(Box::new(engine))
    })
}

/// personal: the engine as bytes that `rust_content_blocker_create` loads again, which C++ frees with
/// `rust_content_blocker_free_string`.
#[unsafe(no_mangle)]
pub extern "C" fn rust_content_blocker_serialize(engine: Option<&ContentBlockerEngine>) -> ContentBlockerString {
    abort_on_panic(|| bytes_to_ffi(engine.map(serialize_engine).unwrap_or_default()))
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

#[unsafe(no_mangle)]
pub extern "C" fn rust_content_blocker_matches(
    engine: Option<&ContentBlockerEngine>,
    url: ak::Span<'_, u8>,
    source_url: ak::Span<'_, u8>,
    request_type: ak::Span<'_, u8>,
) -> bool {
    abort_on_panic(|| {
        let Some(engine) = engine else {
            return false;
        };
        let Some(url) = as_str(url) else {
            return false;
        };
        let Some(source_url) = as_str(source_url) else {
            return false;
        };
        let Some(request_type) = as_str(request_type) else {
            return false;
        };

        // The content blocker interface does not currently provide the request method.
        let Ok(request) = adblock::request::Request::new(url, source_url, request_type, "") else {
            return false;
        };

        engine.engine.check_network_request(&request).should_block()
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
            engine.engine.url_cosmetic_resources(url).injected_script,
        ))
    })
}

/// # Safety
/// - `data` and `length` must match a string returned by `rust_content_blocker_cosmetic_css`,
///   `rust_content_blocker_injected_script` or `rust_content_blocker_serialize`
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
        let engine = rust_content_blocker_create(ak::Span::new(rules.as_bytes()));
        let script = |url: &str| {
            // SAFETY: The engine was just created.
            let string =
                rust_content_blocker_injected_script(unsafe { engine.as_ref() }, ak::Span::new(url.as_bytes()));
            let script = if string.data.is_null() {
                String::new()
            } else {
                // SAFETY: The string came from string_to_ffi.
                String::from_utf8(
                    unsafe { Box::from_raw(std::ptr::slice_from_raw_parts_mut(string.data, string.length)) }.into_vec(),
                )
                .unwrap()
            };
            script
        };
        assert!(script("https://a.example/").contains("trustedDemo"));
        assert!(!script("https://b.example/").contains("trustedDemo"));
        assert!(script("https://c.example/").contains("function demo"));
        assert!(script("https://c.example/").starts_with("(function() {\nconst scriptletGlobals = {};"));
        assert!(script("https://d.example/").is_empty());
        // SAFETY: The engine was created above.
        unsafe { rust_content_blocker_free(engine) };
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

    #[test]
    fn a_serialized_engine_works_like_the_one_it_came_from() {
        let resources =
            r#"[{"name":"demo.js","kind":{"mime":"application/javascript"},"content":"ZnVuY3Rpb24gZGVtbygpe30="}]"#;
        let trusted = "";
        let other = "||ads.example^\nexample.com##.banner\n##.one, .two\n##.x, div > .y\nc.example##+js(demo)\n";
        let rules = format!(
            "! roqu:layout {} {}\n{trusted}{other}{resources}",
            trusted.len(),
            resources.len()
        );
        let original = rust_content_blocker_create(ak::Span::new(rules.as_bytes()));
        // SAFETY: The engine was just created.
        let original_ref = unsafe { original.as_ref() };
        let serialized = rust_content_blocker_serialize(original_ref);
        // SAFETY: The bytes came from bytes_to_ffi.
        let serialized =
            unsafe { Box::from_raw(std::ptr::slice_from_raw_parts_mut(serialized.data, serialized.length)) };
        let loaded = rust_content_blocker_create(ak::Span::new(&serialized[..]));
        assert!(!loaded.is_null());
        // SAFETY: The engine was just created.
        let loaded_ref = unsafe { loaded.as_ref() };

        for engine in [original_ref, loaded_ref] {
            let span = |s: &'static str| ak::Span::new(s.as_bytes());
            assert!(rust_content_blocker_has_cosmetic_rules(engine));
            assert!(rust_content_blocker_matches(
                engine,
                span("https://ads.example/a.js"),
                span("https://site.example/"),
                span("script")
            ));
            assert!(!rust_content_blocker_matches(
                engine,
                span("https://fine.example/a.js"),
                span("https://site.example/"),
                span("script")
            ));
            let css = ffi_string(rust_content_blocker_cosmetic_css(
                engine,
                span("https://example.com/"),
                span("one\ny"),
                span(""),
            ));
            assert!(css.contains(".banner"), "{css}");
            assert!(css.contains(".one, .two"), "{css}");
            assert!(css.contains(".x, div > .y"), "{css}");
            assert!(
                ffi_string(rust_content_blocker_injected_script(engine, span("https://c.example/")))
                    .contains("function demo")
            );
        }

        // Damaged bytes give no engine rather than a wrong one.
        let mut damaged = serialized.to_vec();
        damaged.truncate(damaged.len() / 2);
        assert!(rust_content_blocker_create(ak::Span::new(&damaged[..])).is_null());

        // Rules without any element hiding have no cosmetic rules.
        let network_only = rust_content_blocker_create(ak::Span::new(b"||ads.example^\n"));
        // SAFETY: The engine was just created.
        assert!(!rust_content_blocker_has_cosmetic_rules(unsafe {
            network_only.as_ref()
        }));
        // SAFETY: The engines were created above.
        unsafe {
            rust_content_blocker_free(original);
            rust_content_blocker_free(loaded);
            rust_content_blocker_free(network_only);
        }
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
