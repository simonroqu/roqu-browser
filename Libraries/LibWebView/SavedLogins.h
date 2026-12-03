/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Error.h>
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

WEBVIEW_API String serialize_saved_logins(Vector<SavedLogin> const&);
WEBVIEW_API ErrorOr<Vector<SavedLogin>> parse_saved_logins(StringView json);

// A script for the top-level document of url that fills its login forms, if a login is saved for its origin.
WEBVIEW_API Optional<String> saved_login_fill_script(Vector<SavedLogin> const&, URL::URL const&);

}
