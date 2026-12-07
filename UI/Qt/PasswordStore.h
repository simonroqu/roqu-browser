/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/String.h>
#include <LibURL/Forward.h>

namespace Ladybird {

class BrowserWindow;

}

// Saved logins live as one item in the system keyring (Secret Service, e.g. GNOME Keyring), which keeps them
// encrypted. The browser only holds them in memory.
namespace Ladybird::PasswordStore {

// Reads the logins from the keyring in the background, also again once Settings changed them.
void load();

// Asks which browser to import from, explains how to export its passwords as CSV, and adds them to the keyring.
void import_csv(BrowserWindow&);

// Asks whether to save the login that the user just submitted on url as a new account of its site, or to update the
// password of the saved one. A username alone (an empty password) waits for the password of the login's next step.
void offer_to_save(BrowserWindow&, URL::URL const&, String username, String password);

// Fills the login forms of the page that view_id just loaded from url, once the keyring has answered.
void fill_logins(URL::URL const&, u64 view_id);

}
