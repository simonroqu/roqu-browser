/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/Error.h>
#include <AK/Function.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <LibURL/Forward.h>
#include <LibWebView/Export.h>

namespace WebView {

// A username and password saved for the pages of one origin.
struct SavedLogin {
    String origin;
    String username;
    String password;
    i64 last_used_ms { 0 };
};

// Reads the password CSV that a browser or password manager exports: Firefox and its forks (Zen, LibreWolf),
// Chromium and its forks (Chrome, Brave, Edge, Vivaldi), Safari, Bitwarden, 1Password.
WEBVIEW_API ErrorOr<Vector<SavedLogin>> parse_login_csv(StringView);

// Logins of new_logins replace those of the same origin and username.
WEBVIEW_API void merge_saved_logins(Vector<SavedLogin>& logins, Vector<SavedLogin> new_logins);

// The web origin of a site that the user typed (a URL, or a host that gets https://), if it has one.
WEBVIEW_API Optional<String> saved_login_origin_of(StringView site);

// Writes the logins as a password CSV that other browsers and password managers import, to a new file in directory
// that only the user can read, and returns its path.
WEBVIEW_API ErrorOr<ByteString> export_saved_logins_csv(Vector<SavedLogin> const&, StringView directory);

WEBVIEW_API String serialize_saved_logins(Vector<SavedLogin> const&);
WEBVIEW_API ErrorOr<Vector<SavedLogin>> parse_saved_logins(StringView json);

// The indices of the logins that belong to the page at url (its site), best first: those of its own host, then by
// when they were used last.
WEBVIEW_API Vector<size_t> matching_saved_logins(Vector<SavedLogin> const&, URL::URL const&);

// What a login submitted on the page at url changes: nothing (it's saved), a new account for the site, or a new
// password for the saved login at updated_index.
struct SubmittedLoginChange {
    enum class Kind : u8 {
        None,
        New,
        Update,
    };
    Kind kind { Kind::None };
    size_t updated_index { 0 };
};
WEBVIEW_API SubmittedLoginChange submitted_login_change(Vector<SavedLogin> const&, URL::URL const&, StringView username, StringView password);

// The site of url that its logins are shared within: its registrable domain, or its host where it has none.
WEBVIEW_API String saved_login_site(URL::URL const&);

// The saved logins in the system keyring (Secret Service), through secret-tool. Both block until it answers.
WEBVIEW_API ErrorOr<Vector<SavedLogin>> read_saved_logins_from_keyring();
WEBVIEW_API ErrorOr<void> write_saved_logins_to_keyring(Vector<SavedLogin> const&);

// Whether this system can tell if a password is the one the user logs in with, and whether it is. Checking blocks; a
// wrong password takes PAM a moment, on purpose.
WEBVIEW_API bool can_check_user_password();
WEBVIEW_API bool check_user_password(StringView);

// How the user unlocks the saved logins in Settings: with the password they log in with, which the page asks for and
// check_user_password() checks (Linux and the BSDs); with the system's own prompt (macOS: Touch ID or the Mac's
// password; Windows: its security dialog); or not at all, where the system has neither.
enum class SavedLoginsUnlock : u8 {
    LoginPassword,
    System,
    Unavailable,
};
WEBVIEW_API SavedLoginsUnlock saved_logins_unlock_method();

// Asks the system's prompt to confirm the user for the action, which completes "Roqu Browser is trying to …". The answer
// comes later, on the event loop that asked.
WEBVIEW_API void verify_user_with_system(String action, Function<void(bool is_verified)> on_complete);

// A script for the top-level document of url that fills its login forms with the best login of its site, and lets
// the user pick another one from a list at the fields, if any login belongs to it.
WEBVIEW_API Optional<String> saved_login_fill_script(Vector<SavedLogin> const&, URL::URL const&);

}
