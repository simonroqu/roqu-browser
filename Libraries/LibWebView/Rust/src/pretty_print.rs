/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Roqu's DevTools: minified JavaScript or CSS laid out to read, one statement or declaration a line, indented by its
//! braces. Strings, template literals and comments are kept as they are.

use crate::ffi_bytes::FfiBytes;
use crate::rust_panic::abort_on_panic;
use std::ffi::c_void;

const INDENT: &str = "    ";

pub fn pretty_print(source: &str, is_css: bool) -> String {
    let chars: Vec<char> = source.chars().collect();
    let mut out = String::with_capacity(source.len() + source.len() / 4);
    let mut depth: usize = 0;
    // Parentheses: a `;` inside them (a for loop's head) doesn't end a line.
    let mut parens: usize = 0;
    let mut at_line_start = true;
    let mut index = 0;

    let newline = |out: &mut String, depth: usize, at_line_start: &mut bool| {
        while out.ends_with(' ') {
            out.pop();
        }
        if !out.is_empty() && !out.ends_with('\n') {
            out.push('\n');
        }
        for _ in 0..depth {
            out.push_str(INDENT);
        }
        *at_line_start = true;
    };

    while index < chars.len() {
        let c = chars[index];
        // Strings and template literals, up to their closing quote.
        if c == '"' || c == '\'' || c == '`' {
            let start = index;
            index += 1;
            while index < chars.len() && chars[index] != c {
                if chars[index] == '\\' {
                    index += 1;
                }
                index += 1;
            }
            index = (index + 1).min(chars.len());
            out.extend(&chars[start..index]);
            at_line_start = false;
            continue;
        }
        // Comments, as they are.
        if c == '/' && chars.get(index + 1) == Some(&'*') {
            let start = index;
            index += 2;
            while index + 1 < chars.len() && !(chars[index] == '*' && chars[index + 1] == '/') {
                index += 1;
            }
            index = (index + 2).min(chars.len());
            out.extend(&chars[start..index]);
            continue;
        }
        if !is_css && c == '/' && chars.get(index + 1) == Some(&'/') {
            while index < chars.len() && chars[index] != '\n' {
                out.push(chars[index]);
                index += 1;
            }
            newline(&mut out, depth, &mut at_line_start);
            continue;
        }
        match c {
            '\n' | '\r' | '\t' | ' ' => {
                // Space is kept between words; line breaks come from the braces and semicolons.
                if !at_line_start && !out.ends_with(' ') {
                    out.push(' ');
                }
            }
            '{' => {
                if !out.ends_with([' ', '(', '[']) && !at_line_start {
                    out.push(' ');
                }
                out.push('{');
                depth += 1;
                newline(&mut out, depth, &mut at_line_start);
            }
            '}' => {
                depth = depth.saturating_sub(1);
                newline(&mut out, depth, &mut at_line_start);
                out.push('}');
                at_line_start = false;
                // A block ends a statement, unless a `,` `;` `)` or `.` goes on with it.
                let next = chars[index + 1..].iter().find(|c| !c.is_whitespace());
                // In CSS, a `.` after a block starts the next rule's selector.
                if (is_css || !matches!(next, Some(',' | ';' | ')' | '.' | ']'))) && parens == 0 {
                    newline(&mut out, depth, &mut at_line_start);
                }
            }
            ';' => {
                out.push(';');
                at_line_start = false;
                if parens == 0 {
                    newline(&mut out, depth, &mut at_line_start);
                } else {
                    out.push(' ');
                }
            }
            '(' => {
                parens += 1;
                out.push('(');
                at_line_start = false;
            }
            ')' => {
                parens = parens.saturating_sub(1);
                out.push(')');
                at_line_start = false;
            }
            _ => {
                out.push(c);
                at_line_start = false;
            }
        }
        index += 1;
    }
    while out.ends_with(' ') || out.ends_with('\n') {
        out.pop();
    }
    out.push('\n');
    out
}

/// Gives `on_result` the source laid out to read.
///
/// # Safety
/// The bytes are valid for the call; `on_result` takes `context`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_pretty_print(
    source: FfiBytes,
    is_css: bool,
    context: *mut c_void,
    on_result: unsafe extern "C" fn(context: *mut c_void, result: FfiBytes),
) {
    abort_on_panic(|| {
        // SAFETY: The caller says so.
        let source = unsafe { source.to_string_lossy() };
        let result = pretty_print(&source, is_css);
        // SAFETY: The callback takes the context, and the bytes live for the call.
        unsafe { on_result(context, FfiBytes::from_slice(result.as_bytes())) };
    });
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn lays_out_javascript() {
        let source = r#"function a(b){if(b){return "x;{y}"}for(let i=0;i<3;i++){c(i)}}a(1);"#;
        assert_eq!(
            pretty_print(source, false),
            "function a(b) {\n    if(b) {\n        return \"x;{y}\"\n    }\n    for(let i=0; i<3; i++) {\n        c(i)\n    }\n}\na(1);\n"
        );
    }

    #[test]
    fn lays_out_css() {
        let source = ".a{color:red;margin:0}.d{top:0}/* note */.b>.c{padding:1px}";
        assert_eq!(
            pretty_print(source, true),
            ".a {\n    color:red;\n    margin:0\n}\n.d {\n    top:0\n}\n/* note */.b>.c {\n    padding:1px\n}\n"
        );
    }

    #[test]
    fn keeps_objects_in_calls_together() {
        assert_eq!(pretty_print("f({a:1},2);", false), "f({\n    a:1\n},2);\n");
    }
}
