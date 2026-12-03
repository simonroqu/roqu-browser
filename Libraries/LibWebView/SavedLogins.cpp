/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/QuickSort.h>
#include <AK/StringBuilder.h>
#include <LibURL/Parser.h>
#include <LibURL/URL.h>
#include <LibWebView/SavedLogins.h>

namespace WebView {

// RFC 4180: fields split by commas, rows by CRLF or LF, quoted fields may hold either, "" is a quote.
static ErrorOr<Vector<Vector<String>>> parse_csv(StringView csv)
{
    Vector<Vector<String>> rows;
    Vector<String> row;
    StringBuilder field;
    bool in_quotes = false;
    bool row_has_content = false;

    auto end_field = [&]() -> ErrorOr<void> {
        TRY(row.try_append(TRY(field.to_string())));
        field.clear();
        return {};
    };
    auto end_row = [&]() -> ErrorOr<void> {
        TRY(end_field());
        if (row_has_content)
            TRY(rows.try_append(move(row)));
        row = {};
        row_has_content = false;
        return {};
    };

    for (size_t i = 0; i < csv.length(); ++i) {
        char c = csv[i];
        if (in_quotes) {
            if (c == '"' && i + 1 < csv.length() && csv[i + 1] == '"') {
                field.append('"');
                ++i;
            } else if (c == '"') {
                in_quotes = false;
            } else {
                field.append(c);
            }
            continue;
        }
        if (c == '"') {
            in_quotes = true;
            row_has_content = true;
        } else if (c == ',') {
            TRY(end_field());
            row_has_content = true;
        } else if (c == '\n') {
            TRY(end_row());
        } else if (c != '\r') {
            field.append(c);
            row_has_content = true;
        }
    }
    if (in_quotes)
        return Error::from_string_literal("CSV ends inside a quoted field");
    TRY(end_row());
    return rows;
}

static Optional<String> web_origin_of(StringView url_string)
{
    auto url = URL::Parser::basic_parse(url_string);
    if (!url.has_value() || (url->scheme() != "https"sv && url->scheme() != "http"sv))
        return {};
    return url->origin().serialize();
}

ErrorOr<Vector<SavedLogin>> parse_login_csv(StringView csv)
{
    if (csv.starts_with("\xEF\xBB\xBF"sv))
        csv = csv.substring_view(3);

    auto rows = TRY(parse_csv(csv));
    if (rows.is_empty())
        return Error::from_string_literal("The CSV is empty");

    auto column = [&](StringView name, StringView alias = {}) -> Optional<size_t> {
        return rows[0].find_first_index_if([&](auto const& header) {
            return header.equals_ignoring_ascii_case(name) || (!alias.is_empty() && header.equals_ignoring_ascii_case(alias));
        });
    };
    // Firefox and its forks, Chromium and its forks, Safari and 1Password name them url, username and password, in
    // some case. Bitwarden names them login_uri, login_username and login_password.
    auto url_column = column("url"sv, "login_uri"sv);
    auto username_column = column("username"sv, "login_username"sv);
    auto password_column = column("password"sv, "login_password"sv);
    if (!url_column.has_value() || !username_column.has_value() || !password_column.has_value())
        return Error::from_string_literal("The CSV has no url, username and password columns");
    auto http_realm_column = column("httpRealm"sv);
    auto last_used_column = column("timeLastUsed"sv);

    Vector<SavedLogin> logins;
    for (size_t i = 1; i < rows.size(); ++i) {
        auto const& row = rows[i];
        auto field = [&](Optional<size_t> index) -> StringView {
            return index.has_value() && *index < row.size() ? row[*index].bytes_as_string_view() : StringView {};
        };

        // ponytail: logins for HTTP authentication (httpRealm) are skipped, there's no dialog to fill.
        if (!field(http_realm_column).is_empty() || field(password_column).is_empty())
            continue;
        auto origin = web_origin_of(field(url_column));
        if (!origin.has_value())
            continue;

        TRY(logins.try_append({
            .origin = origin.release_value(),
            .username = TRY(String::from_utf8(field(username_column))),
            .password = TRY(String::from_utf8(field(password_column))),
            .last_used_ms = field(last_used_column).to_number<i64>().value_or(0),
        }));
    }
    return logins;
}

void merge_saved_logins(Vector<SavedLogin>& logins, Vector<SavedLogin> new_logins)
{
    for (auto& new_login : new_logins) {
        logins.remove_all_matching([&](auto const& login) {
            return login.origin == new_login.origin && login.username == new_login.username;
        });
        logins.append(move(new_login));
    }
}

String serialize_saved_logins(Vector<SavedLogin> const& logins)
{
    JsonArray array;
    for (auto const& login : logins) {
        JsonObject object;
        object.set("origin"sv, login.origin);
        object.set("username"sv, login.username);
        object.set("password"sv, login.password);
        object.set("last_used_ms"sv, login.last_used_ms);
        array.must_append(move(object));
    }
    return array.serialized();
}

ErrorOr<Vector<SavedLogin>> parse_saved_logins(StringView json)
{
    auto value = TRY(JsonValue::from_string(json));
    if (!value.is_array())
        return Error::from_string_literal("Saved logins are not a JSON array");

    Vector<SavedLogin> logins;
    TRY(value.as_array().try_for_each([&](JsonValue const& entry) -> ErrorOr<void> {
        if (!entry.is_object())
            return {};
        auto const& object = entry.as_object();
        auto origin = object.get_string("origin"sv);
        auto username = object.get_string("username"sv);
        auto password = object.get_string("password"sv);
        if (!origin.has_value() || !username.has_value() || !password.has_value())
            return {};
        TRY(logins.try_append({ *origin, *username, *password, object.get_integer<i64>("last_used_ms"sv).value_or(0) }));
        return {};
    }));
    return logins;
}

// Fills each empty password field once, and the text field before it with the username, as Firefox does. A
// field marked autocomplete="username" gets the username even without a password field (logins in two steps).
// The origin is checked again in the page, in case it navigated away before the script arrived.
static constexpr auto fill_script_template = R"~~~((() => {
    const login = @LOGIN@;
    if (location.origin !== login.origin)
        return;
    const filled = new WeakSet();
    const valueSetter = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value").set;
    const fill = (input, value) => {
        if (filled.has(input) || input.value || input.disabled || input.readOnly)
            return;
        filled.add(input);
        valueSetter.call(input, value);
        input.dispatchEvent(new Event("input", { bubbles: true }));
        input.dispatchEvent(new Event("change", { bubbles: true }));
    };
    const fillAll = () => {
        for (const password of document.querySelectorAll("input[type=password]")) {
            const inputs = [...(password.form ?? document).querySelectorAll("input")];
            const username = inputs.slice(0, inputs.indexOf(password)).reverse().find(input => ["text", "email", "tel"].includes(input.type));
            if (username)
                fill(username, login.username);
            fill(password, login.password);
        }
        for (const username of document.querySelectorAll("input[autocomplete~=username]"))
            fill(username, login.username);
    };
    fillAll();
    // ponytail: forms added later are filled for 60 s after load; a form that shows up later stays empty.
    // At most every 250 ms, not 250 ms after the last change: on a page that keeps changing, that would never come.
    let timer = null;
    const observer = new MutationObserver(() => {
        timer ??= setTimeout(() => {
            timer = null;
            fillAll();
        }, 250);
    });
    observer.observe(document, { childList: true, subtree: true });
    setTimeout(() => observer.disconnect(), 60000);
})();)~~~"sv;

Optional<String> saved_login_fill_script(Vector<SavedLogin> const& logins, URL::URL const& url)
{
    if (url.scheme() != "https"sv && url.scheme() != "http"sv)
        return {};
    auto origin = url.origin().serialize();

    // A login saved for http:// is also used for the same host over https://, but never the other way around.
    Optional<String> http_origin;
    if (url.scheme() == "https"sv)
        http_origin = MUST(String::formatted("http{}", origin.bytes_as_string_view().substring_view(5)));

    Vector<SavedLogin const*> matches;
    for (auto const& login : logins) {
        if (login.origin == origin || login.origin == http_origin)
            matches.append(&login);
    }
    if (matches.is_empty())
        return {};

    // ponytail: with several accounts for one site, the one used last is filled; no account picker yet.
    quick_sort(matches, [](auto const& a, auto const& b) { return a->last_used_ms > b->last_used_ms; });

    JsonObject login;
    login.set("origin"sv, origin);
    login.set("username"sv, matches.first()->username);
    login.set("password"sv, matches.first()->password);
    return MUST(MUST(String::from_utf8(fill_script_template)).replace("@LOGIN@"sv, login.serialized(), ReplaceMode::FirstOnly));
}

}
