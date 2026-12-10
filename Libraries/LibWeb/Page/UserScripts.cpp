/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/NeverDestroyed.h>
#include <AK/Utf16String.h>
#include <LibFetch/Loader/ContentBlocker.h>
#include <LibURL/Parser.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/DOM/Element.h>
#include <LibWeb/HTML/LocalNavigable.h>
#include <LibWeb/HTML/Scripting/ClassicScript.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/Page/Page.h>
#include <LibWeb/Page/UserScripts.h>
#include <LibWeb/WebDriver/ElementReference.h>
#include <LibWebCommon/UIEvents/MouseButton.h>

namespace Web {

extern "C" {
// Defined in Bindings/Rust/src/web_extensions/trusted_click.rs.
void web_user_scripts_provide_trusted_click(HTML::EnvironmentSettingsObject&, bool provide);

// Called by Bindings/Rust/src/web_extensions/trusted_click.rs.
bool web_user_scripts_trusted_click(DOM::Element&);
}

static Vector<String>& user_scripts()
{
    static NeverDestroyed<Vector<String>> scripts;
    return *scripts;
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

// Clicks the middle of the element as if the user did, so the events are trusted (isTrusted), which some sites
// require. Returns whether it clicked.
// ponytail: top-level documents only, since iframes would need their offset in the page added.
bool web_user_scripts_trusted_click(DOM::Element& element)
{
    auto& document = element.document();
    auto navigable = document.navigable();
    if (!navigable || !navigable->is_top_level_traversable() || !element.is_connected())
        return false;

    auto rect = WebDriver::bounding_client_rect(element);
    if (rect.is_empty())
        return false;

    auto& page = document.page();
    auto position = page.css_to_device_point(rect.center());
    auto button = to_underlying(UIEvents::MouseButton::Primary);
    page.handle_mousedown(position, position, button, button, 0, 1);
    page.handle_mouseup(position, position, button, 0, 0);
    return true;
}

// The scriptlets that the content blocker's filters (uBlock Origin's `##+js(...)`) inject into the document, chosen by
// the rules for `url`.
static void run_content_blocker_scriptlets(DOM::Document& document, URL::URL const& url)
{
    if (!document.content_blocking_enabled())
        return;
    auto source = ContentBlocker::the().injected_script_for_url(url);
    if (source.is_empty())
        return;
    auto& settings = document.relevant_settings_object();
    auto script = HTML::ClassicScript::create("scriptlets"sv, move(source), settings, settings.api_base_url());
    (void)script->run();
}

void run_content_blocker_scriptlets_in_initial_about_blank(DOM::Document& document, DOM::Document const& creator)
{
    // Like uBlock Origin, by the rules of the page that made the frame: otherwise the page could take a fetch, Request,
    // JSON and the like from a new iframe that no scriptlet has touched. A creator that is itself about:blank stands for
    // the page it inherited its origin from, and the rules only look at the host.
    auto url = creator.url();
    if (url.scheme() == "about"sv) {
        if (creator.origin().is_opaque())
            return;
        auto origin_url = URL::Parser::basic_parse(creator.origin().serialize());
        if (!origin_url.has_value())
            return;
        url = origin_url.release_value();
    }
    run_content_blocker_scriptlets(document, url);
}

void run_user_scripts(DOM::Document& document)
{
    run_content_blocker_scriptlets(document, document.url());

    if (user_scripts().is_empty())
        return;

    auto url = document.url().serialize();
    auto& settings = document.relevant_settings_object();

    // NB: ladybirdTrustedClick only exists while user scripts run, before any of the page's scripts, so only user
    //     scripts can take it. They must keep it inside a function scope, since a top-level const would be a global.
    web_user_scripts_provide_trusted_click(settings, true);

    for (auto const& source : user_scripts()) {
        if (!user_script_matches(source, url))
            continue;
        auto script = HTML::ClassicScript::create("userscript"sv, Utf16String::from_utf8(source), settings, settings.api_base_url());
        // NB: Errors are reported to the page's console like any other script error.
        (void)script->run();
    }

    web_user_scripts_provide_trusted_click(settings, false);
}

}
