/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ByteBuffer.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/QuickSort.h>
#include <AK/StringBuilder.h>
#include <LibCore/EventLoop.h>
#include <LibThreading/Thread.h>
#include <LibURL/Parser.h>
#include <LibURL/URL.h>
#include <LibWebView/PlatformAuthenticatorBackend.h>
#include <LibWebView/SavedLogins.h>

#include <RustFFI.h>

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

// Fills each empty password field once with the best login, and the text field before it with the username, as Firefox
// does. A field marked autocomplete="username" gets the username even without a password field (logins in two steps).
// Focusing or clicking a login field shows the site's logins in a list below it (when there's more than one, or the
// field is empty); clicking one, or choosing it with the arrow keys and Enter, fills it in, replacing what's there.
// The origin is checked again in the page, in case it navigated away before the script arrived.
static constexpr auto fill_script_template = R"~~~((() => {
    const pageOrigin = @PAGE_ORIGIN@;
    const logins = @LOGINS@;
    if (location.origin !== pageOrigin || logins.length === 0)
        return;
    const valueSetter = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value").set;
    const setValue = (input, value) => {
        valueSetter.call(input, value);
        input.dispatchEvent(new Event("input", { bubbles: true }));
        input.dispatchEvent(new Event("change", { bubbles: true }));
    };
    const usable = input => !input.disabled && !input.readOnly;
    const inputsOf = input => [...(input.form ?? document).querySelectorAll("input")];
    // The username field of a password field: the last text, email or telephone field before it.
    const usernameFieldOf = password => {
        const inputs = inputsOf(password);
        return inputs.slice(0, inputs.indexOf(password)).reverse().find(input => ["text", "email", "tel"].includes(input.type)) ?? null;
    };
    // The password field after a username field, in its form.
    const passwordFieldOf = username => {
        const inputs = inputsOf(username);
        return inputs.slice(inputs.indexOf(username) + 1).find(input => input.type === "password") ?? null;
    };
    const isLoginField = input => {
        if (!(input instanceof HTMLInputElement))
            return false;
        if (input.type === "password" || input.matches("input[autocomplete~=username]"))
            return true;
        const password = passwordFieldOf(input);
        return password !== null && usernameFieldOf(password) === input;
    };

    const autofilled = new WeakSet();
    const fillOnce = (input, value) => {
        if (autofilled.has(input) || input.value || !usable(input))
            return;
        autofilled.add(input);
        setValue(input, value);
    };
    const fillAll = () => {
        const best = logins[0];
        for (const password of document.querySelectorAll("input[type=password]")) {
            const username = usernameFieldOf(password);
            if (username)
                fillOnce(username, best.username);
            fillOnce(password, best.password);
        }
        for (const username of document.querySelectorAll("input[autocomplete~=username]"))
            fillOnce(username, best.username);
    };
    // Fills the fields that input belongs to with login, replacing what they hold.
    const choose = (input, login) => {
        const isPassword = input.type === "password";
        const username = isPassword ? usernameFieldOf(input) : input;
        const password = isPassword ? input : passwordFieldOf(input);
        if (username && usable(username))
            setValue(username, login.username);
        if (password && usable(password))
            setValue(password, login.password);
    };

    let picker = null;
    const closePicker = () => {
        picker?.host.remove();
        picker = null;
    };
    const select = index => {
        picker.selected = index;
        picker.buttons.forEach((button, i) => button.classList.toggle("selected", i === index));
    };
    const openPicker = input => {
        closePicker();
        if (!usable(input) || (logins.length < 2 && input.value))
            return;
        const host = document.createElement("roqu-login-picker");
        const rect = input.getBoundingClientRect();
        host.style.cssText = `all: initial !important; display: block !important; position: fixed !important; z-index: 2147483647 !important; left: ${rect.left}px !important; top: ${rect.bottom + 2}px !important; min-width: ${Math.max(rect.width, 200)}px !important;`;
        const root = host.attachShadow({ mode: "closed" });
        const style = document.createElement("style");
        style.textContent = `
            .list { box-sizing: border-box; min-width: inherit; padding: 4px; border: 1px solid rgba(0, 0, 0, 0.12); border-radius: 8px;
                    background: #fff; color: #1d1d1f; box-shadow: 0 6px 20px rgba(0, 0, 0, 0.18); font: 13px system-ui, sans-serif; }
            button { display: block; width: 100%; padding: 6px 10px; border: 0; border-radius: 5px; background: none; color: inherit;
                     font: inherit; text-align: left; cursor: pointer; }
            button:hover, button.selected { background: rgba(0, 0, 0, 0.07); }
            .site { display: block; font-size: 11px; opacity: 0.6; }
            @media (prefers-color-scheme: dark) {
                .list { border-color: rgba(255, 255, 255, 0.12); background: #2b2b2e; color: #f2f2f2; }
                button:hover, button.selected { background: rgba(255, 255, 255, 0.1); }
            }`;
        const list = document.createElement("div");
        list.className = "list";
        const buttons = logins.map(login => {
            const button = document.createElement("button");
            button.type = "button";
            button.textContent = login.username || "(no username)";
            if (login.host !== location.host) {
                const site = document.createElement("span");
                site.className = "site";
                site.textContent = login.host;
                button.append(site);
            }
            // NB: The field keeps the focus, so the list stays until the click.
            button.addEventListener("mousedown", event => event.preventDefault());
            button.addEventListener("click", () => {
                choose(input, login);
                closePicker();
            });
            return button;
        });
        list.append(...buttons);
        root.append(style, list);
        document.documentElement.append(host);
        picker = { host, input, buttons, selected: -1 };
    };

    document.addEventListener("focusin", event => {
        if (isLoginField(event.target))
            openPicker(event.target);
    }, true);
    document.addEventListener("click", event => {
        if (!picker && isLoginField(event.target) && event.target === document.activeElement)
            openPicker(event.target);
    }, true);
    document.addEventListener("focusout", event => {
        if (picker && event.target === picker.input)
            closePicker();
    }, true);
    document.addEventListener("keydown", event => {
        if (!picker || event.target !== picker.input)
            return;
        const count = picker.buttons.length;
        if (event.key === "ArrowDown" || event.key === "ArrowUp") {
            select((picker.selected + (event.key === "ArrowDown" ? 1 : count - 1)) % count);
        } else if (event.key === "Enter" && picker.selected >= 0) {
            choose(picker.input, logins[picker.selected]);
            closePicker();
        } else if (event.key === "Escape") {
            closePicker();
        } else {
            return;
        }
        event.preventDefault();
        event.stopImmediatePropagation();
    }, true);
    // The list stays where the field was, so it goes when the page scrolls or resizes.
    window.addEventListener("scroll", closePicker, true);
    window.addEventListener("resize", closePicker);

    fillAll();
    // ponytail: forms added later are filled for 60 s after load; a form that shows up later stays empty, but its
    // fields still get the list.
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

// Where a login was saved, or the page it is for, as the Rust side compares them.
struct LoginPlaceStrings {
    String scheme;
    String host_and_port;
    String site;
};

static Optional<LoginPlaceStrings> login_place_of(URL::URL const& url)
{
    if ((url.scheme() != "https"sv && url.scheme() != "http"sv) || !url.host().has_value())
        return {};
    auto origin = url.origin().serialize();
    auto host_and_port = MUST(origin.substring_from_byte_offset(url.scheme().bytes().size() + 3));
    return LoginPlaceStrings { MUST(String::from_utf8(url.scheme())), move(host_and_port), url.host()->registrable_domain().value_or({}) };
}

static FFI::FfiBytes ffi_bytes(String const& string)
{
    return { string.bytes().data(), string.bytes().size() };
}

static FFI::FfiLoginPlace ffi_place(LoginPlaceStrings const& place)
{
    return { ffi_bytes(place.scheme), ffi_bytes(place.host_and_port), ffi_bytes(place.site) };
}

// The logins as the Rust side takes them. A login whose origin doesn't parse gets an empty place, which matches nothing.
struct FfiLogins {
    Vector<LoginPlaceStrings> places;
    Vector<FFI::FfiLogin> logins;
};

static FfiLogins ffi_logins(Vector<SavedLogin> const& logins)
{
    FfiLogins result;
    result.places.ensure_capacity(logins.size());
    for (auto const& login : logins) {
        auto url = URL::Parser::basic_parse(login.origin);
        result.places.append(url.has_value() ? login_place_of(*url).value_or({}) : LoginPlaceStrings {});
    }
    for (size_t i = 0; i < logins.size(); ++i)
        result.logins.append({ ffi_place(result.places[i]), ffi_bytes(logins[i].username), ffi_bytes(logins[i].password), logins[i].last_used_ms });
    return result;
}

Vector<size_t> matching_saved_logins(Vector<SavedLogin> const& logins, URL::URL const& url)
{
    Vector<size_t> matches;
    auto page = login_place_of(url);
    if (!page.has_value())
        return matches;
    auto ffi = ffi_logins(logins);
    auto ffi_page = ffi_place(*page);
    FFI::webview_matching_saved_logins(&ffi_page, ffi.logins.data(), ffi.logins.size(), &matches, [](void* context, size_t index) {
        static_cast<Vector<size_t>*>(context)->append(index);
    });
    return matches;
}

SubmittedLoginChange submitted_login_change(Vector<SavedLogin> const& logins, URL::URL const& url, StringView username, StringView password)
{
    auto page = login_place_of(url);
    if (!page.has_value())
        return {};
    auto ffi = ffi_logins(logins);
    auto ffi_page = ffi_place(*page);
    size_t updated_index = 0;
    auto change = FFI::webview_submitted_login_change(&ffi_page, ffi.logins.data(), ffi.logins.size(),
        { reinterpret_cast<u8 const*>(username.characters_without_null_termination()), username.length() },
        { reinterpret_cast<u8 const*>(password.characters_without_null_termination()), password.length() },
        &updated_index);
    switch (change) {
    case FFI::FfiSubmittedLoginChange::None:
        return {};
    case FFI::FfiSubmittedLoginChange::New:
        return { SubmittedLoginChange::Kind::New, 0 };
    case FFI::FfiSubmittedLoginChange::Update:
        return { SubmittedLoginChange::Kind::Update, updated_index };
    }
    VERIFY_NOT_REACHED();
}

static Error keyring_error(FFI::FfiKeyringResult result)
{
    if (result == FFI::FfiKeyringResult::NotInstalled)
        return Error::from_string_literal("secret-tool is not installed (package libsecret)");
    return Error::from_string_literal("secret-tool could not use the keyring");
}

Optional<String> saved_login_origin_of(StringView site)
{
    site = site.trim_whitespace();
    if (site.is_empty())
        return {};
    if (site.contains("://"sv))
        return web_origin_of(site);
    return web_origin_of(ByteString::formatted("https://{}", site));
}

ErrorOr<ByteString> export_saved_logins_csv(Vector<SavedLogin> const& logins, StringView directory)
{
    auto ffi = ffi_logins(logins);
    ByteString path;
    auto written = FFI::webview_export_saved_logins_csv(ffi.logins.data(), ffi.logins.size(),
        { reinterpret_cast<u8 const*>(directory.characters_without_null_termination()), directory.length() },
        &path, [](void* context, FFI::FfiBytes bytes) {
            *static_cast<ByteString*>(context) = ByteString { reinterpret_cast<char const*>(bytes.data), bytes.length };
        });
    if (!written)
        return Error::from_string_literal("Could not write the file");
    return path;
}

ErrorOr<Vector<SavedLogin>> read_saved_logins_from_keyring()
{
    ByteBuffer json;
    auto result = FFI::webview_read_saved_logins_keyring(&json, [](void* context, FFI::FfiBytes bytes) {
        static_cast<ByteBuffer*>(context)->append(bytes.data, bytes.length);
    });
    if (result != FFI::FfiKeyringResult::Ok)
        return keyring_error(result);
    if (json.is_empty())
        return Vector<SavedLogin> {};
    return parse_saved_logins(StringView { json.bytes() });
}

ErrorOr<void> write_saved_logins_to_keyring(Vector<SavedLogin> const& logins)
{
    auto json = serialize_saved_logins(logins);
    auto result = FFI::webview_write_saved_logins_keyring(ffi_bytes(json));
    if (result != FFI::FfiKeyringResult::Ok)
        return keyring_error(result);
    return {};
}

bool can_check_user_password()
{
    return FFI::webview_can_check_user_password();
}

bool check_user_password(StringView password)
{
    return FFI::webview_check_user_password({ reinterpret_cast<u8 const*>(password.characters_without_null_termination()), password.length() });
}

#if defined(AK_OS_MACOS)
// NB: The passkeys' backend, whose prompt is LocalAuthentication's. It lives as long as the browser, as its answer
//     comes later.
static PlatformAuthenticatorBackend* system_verifier()
{
    static auto* backend = PlatformAuthenticatorBackend::create().leak_ptr();
    return backend;
}
#endif

SavedLoginsUnlock saved_logins_unlock_method()
{
#if defined(AK_OS_MACOS)
    auto* backend = system_verifier();
    return backend && backend->can_verify_user() ? SavedLoginsUnlock::System : SavedLoginsUnlock::Unavailable;
#elif defined(AK_OS_WINDOWS)
    return SavedLoginsUnlock::System;
#else
    return can_check_user_password() ? SavedLoginsUnlock::LoginPassword : SavedLoginsUnlock::Unavailable;
#endif
}

void verify_user_with_system(String action, Function<void(bool)> on_complete)
{
#if defined(AK_OS_MACOS)
    if (auto* backend = system_verifier()) {
        backend->verify_user(action, {}, move(on_complete));
        return;
    }
#elif defined(AK_OS_WINDOWS)
    // NB: Windows' dialog blocks until the user answers, so it waits on a thread of its own.
    auto message = MUST(String::formatted("Roqu Browser is trying to {}. Enter your Windows password to allow this.", action));
    auto thread = Threading::Thread::construct("Windows user check"sv,
        [main_thread_event_loop = Core::EventLoop::current_weak(), message = move(message), on_complete = move(on_complete)]() mutable -> intptr_t {
            auto verified = FFI::webview_verify_windows_user(ffi_bytes(message));
            main_thread_event_loop->deferred_invoke([on_complete = move(on_complete), verified] mutable { on_complete(verified); });
            return 0;
        });
    thread->start();
    thread->detach();
    return;
#else
    (void)action;
#endif
    Core::EventLoop::current().deferred_invoke([on_complete = move(on_complete)] mutable { on_complete(false); });
}

String saved_login_site(URL::URL const& url)
{
    auto place = login_place_of(url);
    if (!place.has_value())
        return {};
    return place->site.is_empty() ? place->host_and_port : place->site;
}

Optional<String> saved_login_fill_script(Vector<SavedLogin> const& logins, URL::URL const& url)
{
    auto matches = matching_saved_logins(logins, url);
    if (matches.is_empty())
        return {};

    // The same account saved for two hosts of the site shows once.
    JsonArray list;
    Vector<SavedLogin const*> listed;
    for (auto index : matches) {
        auto const& login = logins[index];
        auto is_listed = false;
        for (auto const* other : listed)
            is_listed |= other->username == login.username && other->password == login.password;
        if (is_listed)
            continue;
        listed.append(&login);
        auto saved_url = URL::Parser::basic_parse(login.origin);
        auto host = saved_url.has_value() ? login_place_of(*saved_url).map([](auto const& place) { return place.host_and_port; }).value_or({}) : String {};
        JsonObject object;
        object.set("username"sv, login.username);
        object.set("password"sv, login.password);
        object.set("host"sv, host);
        list.must_append(move(object));
    }

    auto script = MUST(String::from_utf8(fill_script_template));
    script = MUST(script.replace("@PAGE_ORIGIN@"sv, JsonValue(url.origin().serialize()).serialized(), ReplaceMode::FirstOnly));
    return MUST(script.replace("@LOGINS@"sv, list.serialized(), ReplaceMode::FirstOnly));
}

}
