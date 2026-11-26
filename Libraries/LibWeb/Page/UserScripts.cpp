/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Utf16String.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/HTML/Scripting/ClassicScript.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/Page/UserScripts.h>

namespace Web {

static Vector<String>& user_scripts()
{
    static Vector<String> scripts;
    return scripts;
}

void set_user_scripts(Vector<String> scripts)
{
    user_scripts() = move(scripts);
}

// ponytail: @match is treated as a plain glob over the whole URL, not the full WebExtension match-pattern grammar.
//           "*://*.example.com/*" also matches the bare "example.com", like browsers do.
static bool url_matches_pattern(StringView url, StringView pattern)
{
    if (url.matches(pattern, CaseSensitivity::CaseSensitive))
        return true;
    if (auto index = pattern.find("://*."sv); index.has_value()) {
        auto bare = ByteString::formatted("{}://{}", pattern.substring_view(0, *index), pattern.substring_view(*index + 5));
        return url.matches(bare, CaseSensitivity::CaseSensitive);
    }
    return false;
}

bool user_script_matches(StringView source, StringView url)
{
    bool in_header = false;
    for (auto line : source.lines()) {
        line = line.trim_whitespace();
        if (line.starts_with("// ==UserScript=="sv)) {
            in_header = true;
            continue;
        }
        if (line.starts_with("// ==/UserScript=="sv))
            break;
        if (!in_header || !line.starts_with("//"sv))
            continue;

        auto parts = line.substring_view(2).trim_whitespace().split_view_if(is_ascii_space);
        if (parts.size() < 2 || (parts[0] != "@match"sv && parts[0] != "@include"sv))
            continue;
        if (url_matches_pattern(url, parts[1]))
            return true;
    }
    // A script without any @match runs nowhere, so a stray file cannot run on every site.
    return false;
}

void run_user_scripts(DOM::Document& document)
{
    if (user_scripts().is_empty())
        return;

    auto url = document.url().serialize();
    auto& settings = document.relevant_settings_object();
    for (auto const& source : user_scripts()) {
        if (!user_script_matches(source, url))
            continue;
        auto script = HTML::ClassicScript::create("userscript"sv, Utf16String::from_utf8(source), settings, settings.api_base_url());
        // NB: Errors are reported to the page's console like any other script error.
        (void)script->run();
    }
}

}
