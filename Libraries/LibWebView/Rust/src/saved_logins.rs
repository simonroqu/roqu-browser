/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Roqu's saved logins: which of them belong to a page, in which order, and what a submitted login changes. LibWebView's
//! C++ keeps the logins and works out each one's site with LibURL.

use crate::ffi_bytes::FfiBytes;
use crate::rust_panic::abort_on_panic;
use std::ffi::c_void;

/// Where a login was saved, or the page it is for.
#[derive(Clone, Copy, Debug)]
pub struct LoginPlace<'a> {
    /// "http" or "https".
    pub scheme: &'a str,
    /// The origin without its scheme: the host, and the port if it isn't the scheme's default.
    pub host_and_port: &'a str,
    /// The host's registrable domain (e.g. bahn.de for accounts.bahn.de), or empty where it has none (an IP address,
    /// localhost, a public suffix).
    pub site: &'a str,
}

#[derive(Clone, Copy, Debug)]
pub struct Login<'a> {
    pub place: LoginPlace<'a>,
    pub username: &'a str,
    pub password: &'a str,
    pub last_used_ms: i64,
}

/// What a login that the user submitted means for the saved ones.
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum SubmittedLoginChange {
    /// It is saved already.
    None,
    /// It is a new account for the site.
    New,
    /// The account with this index is saved for the site with another password.
    Update(usize),
}

/// Whether a login saved at `saved` may be filled into `page`: the same site (all subdomains of one registrable domain,
/// as Bitwarden matches by default), or the same host where there is no registrable domain. A login saved for http://
/// also fills https:// pages, but never the other way around.
fn belongs_to(saved: &LoginPlace<'_>, page: &LoginPlace<'_>) -> bool {
    let scheme_fits = saved.scheme == page.scheme || (saved.scheme == "http" && page.scheme == "https");
    if !scheme_fits || !matches!(page.scheme, "http" | "https") {
        return false;
    }
    saved.host_and_port == page.host_and_port || (!page.site.is_empty() && saved.site == page.site)
}

/// The indices of the logins that belong to `page`: those of its own host first, then by when they were used last.
pub fn matching_logins(page: &LoginPlace<'_>, logins: &[Login<'_>]) -> Vec<usize> {
    let mut matches: Vec<usize> = (0..logins.len())
        .filter(|&index| belongs_to(&logins[index].place, page))
        .collect();
    matches.sort_by_key(|&index| {
        let login = &logins[index];
        (
            login.place.host_and_port != page.host_and_port,
            std::cmp::Reverse(login.last_used_ms),
        )
    });
    matches
}

/// What the login submitted on `page` changes: nothing if one of the page's logins has its username and password, an
/// update of the first with its username otherwise, or else a new account.
pub fn submitted_login_change(
    page: &LoginPlace<'_>,
    logins: &[Login<'_>],
    username: &str,
    password: &str,
) -> SubmittedLoginChange {
    let matches = matching_logins(page, logins);
    let same_username = |index: &&usize| logins[**index].username == username;
    if matches
        .iter()
        .filter(same_username)
        .any(|&index| logins[index].password == password)
    {
        return SubmittedLoginChange::None;
    }
    match matches.iter().find(same_username) {
        Some(&index) => SubmittedLoginChange::Update(index),
        None => SubmittedLoginChange::New,
    }
}

#[repr(C)]
pub struct FfiLoginPlace {
    pub scheme: FfiBytes,
    pub host_and_port: FfiBytes,
    pub site: FfiBytes,
}

#[repr(C)]
pub struct FfiLogin {
    pub place: FfiLoginPlace,
    pub username: FfiBytes,
    pub password: FfiBytes,
    pub last_used_ms: i64,
}

#[repr(u8)]
pub enum FfiSubmittedLoginChange {
    None,
    New,
    Update,
}

/// # Safety
/// The place's bytes are valid for `'a`.
unsafe fn place_from<'a>(place: &FfiLoginPlace, storage: &'a mut [String; 3]) -> LoginPlace<'a> {
    // SAFETY: The caller says so.
    unsafe {
        storage[0] = place.scheme.to_string_lossy();
        storage[1] = place.host_and_port.to_string_lossy();
        storage[2] = place.site.to_string_lossy();
    }
    LoginPlace {
        scheme: &storage[0],
        host_and_port: &storage[1],
        site: &storage[2],
    }
}

/// The strings of each login, which the logins borrow.
struct LoginStrings {
    place: [String; 3],
    username: String,
    password: String,
    last_used_ms: i64,
}

/// # Safety
/// `logins` points to `count` logins whose bytes are valid for the call.
unsafe fn login_strings(logins: *const FfiLogin, count: usize) -> Vec<LoginStrings> {
    if count == 0 {
        return Vec::new();
    }
    // SAFETY: The caller says so.
    let logins = unsafe { std::slice::from_raw_parts(logins, count) };
    logins
        .iter()
        .map(|login| {
            let mut place = [String::new(), String::new(), String::new()];
            // SAFETY: The caller says so.
            unsafe { place_from(&login.place, &mut place) };
            LoginStrings {
                place,
                // SAFETY: The caller says so.
                username: unsafe { login.username.to_string_lossy() },
                // SAFETY: The caller says so.
                password: unsafe { login.password.to_string_lossy() },
                last_used_ms: login.last_used_ms,
            }
        })
        .collect()
}

fn logins_from(strings: &[LoginStrings]) -> Vec<Login<'_>> {
    strings
        .iter()
        .map(|login| Login {
            place: LoginPlace {
                scheme: &login.place[0],
                host_and_port: &login.place[1],
                site: &login.place[2],
            },
            username: &login.username,
            password: &login.password,
            last_used_ms: login.last_used_ms,
        })
        .collect()
}

/// Gives `on_match` the index of each login that belongs to `page`, best first.
///
/// # Safety
/// `logins` points to `login_count` logins; all bytes are valid for the call. `on_match` takes `context`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_matching_saved_logins(
    page: &FfiLoginPlace,
    logins: *const FfiLogin,
    login_count: usize,
    context: *mut c_void,
    on_match: unsafe extern "C" fn(context: *mut c_void, login: usize),
) {
    abort_on_panic(|| {
        let mut page_storage = [String::new(), String::new(), String::new()];
        // SAFETY: The caller says so.
        let page = unsafe { place_from(page, &mut page_storage) };
        // SAFETY: The caller says so.
        let strings = unsafe { login_strings(logins, login_count) };
        for index in matching_logins(&page, &logins_from(&strings)) {
            // SAFETY: The callback takes the context.
            unsafe { on_match(context, index) };
        }
    });
}

/// What the login submitted on `page` changes; for an update, `updated_login` is set to the index of the login whose
/// password changes.
///
/// # Safety
/// As for `webview_matching_saved_logins()`; `updated_login` points to a writable index.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_submitted_login_change(
    page: &FfiLoginPlace,
    logins: *const FfiLogin,
    login_count: usize,
    username: FfiBytes,
    password: FfiBytes,
    updated_login: *mut usize,
) -> FfiSubmittedLoginChange {
    abort_on_panic(|| {
        let mut page_storage = [String::new(), String::new(), String::new()];
        // SAFETY: The caller says so.
        let page = unsafe { place_from(page, &mut page_storage) };
        // SAFETY: The caller says so.
        let strings = unsafe { login_strings(logins, login_count) };
        // SAFETY: The caller says so.
        let (username, password) = unsafe { (username.to_string_lossy(), password.to_string_lossy()) };
        match submitted_login_change(&page, &logins_from(&strings), &username, &password) {
            SubmittedLoginChange::None => FfiSubmittedLoginChange::None,
            SubmittedLoginChange::New => FfiSubmittedLoginChange::New,
            SubmittedLoginChange::Update(index) => {
                // SAFETY: The caller says so.
                unsafe { *updated_login = index };
                FfiSubmittedLoginChange::Update
            }
        }
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    fn place<'a>(scheme: &'a str, host_and_port: &'a str, site: &'a str) -> LoginPlace<'a> {
        LoginPlace {
            scheme,
            host_and_port,
            site,
        }
    }

    fn login<'a>(place: LoginPlace<'a>, username: &'a str, password: &'a str, last_used_ms: i64) -> Login<'a> {
        Login {
            place,
            username,
            password,
            last_used_ms,
        }
    }

    #[test]
    fn matches_logins_of_the_site() {
        let logins = [
            login(place("https", "www.bahn.de", "bahn.de"), "old", "1", 30),
            login(place("https", "accounts.bahn.de", "bahn.de"), "me", "2", 10),
            login(place("https", "accounts.bahn.de", "bahn.de"), "work", "3", 20),
            login(place("https", "bahn.example", "bahn.example"), "other", "4", 40),
            login(place("http", "accounts.bahn.de", "bahn.de"), "plain", "5", 0),
            login(place("https", "192.168.1.1", ""), "router", "6", 0),
        ];

        // Its own host first, by last use, then the rest of the site.
        let page = place("https", "accounts.bahn.de", "bahn.de");
        assert_eq!(matching_logins(&page, &logins), vec![2, 1, 4, 0]);

        // https logins don't fill http pages.
        let page = place("http", "accounts.bahn.de", "bahn.de");
        assert_eq!(matching_logins(&page, &logins), vec![4]);

        // Without a registrable domain, only the same host.
        assert_eq!(matching_logins(&place("https", "192.168.1.1", ""), &logins), vec![5]);
        assert!(matching_logins(&place("https", "192.168.1.2", ""), &logins).is_empty());

        // Other sites and other schemes get nothing.
        assert!(matching_logins(&place("https", "evil.example", "evil.example"), &logins).is_empty());
        assert!(matching_logins(&place("file", "", ""), &logins).is_empty());
    }

    #[test]
    fn tells_what_a_submitted_login_changes() {
        let logins = [
            login(place("https", "www.bahn.de", "bahn.de"), "me", "old", 0),
            login(place("https", "accounts.bahn.de", "bahn.de"), "work", "w", 0),
        ];
        let page = place("https", "accounts.bahn.de", "bahn.de");

        assert_eq!(
            submitted_login_change(&page, &logins, "me", "old"),
            SubmittedLoginChange::None
        );
        assert_eq!(
            submitted_login_change(&page, &logins, "me", "new"),
            SubmittedLoginChange::Update(0)
        );
        assert_eq!(
            submitted_login_change(&page, &logins, "work", "w"),
            SubmittedLoginChange::None
        );
        assert_eq!(
            submitted_login_change(&page, &logins, "guest", "g"),
            SubmittedLoginChange::New
        );

        // A login of another site doesn't count.
        let page = place("https", "example.com", "example.com");
        assert_eq!(
            submitted_login_change(&page, &logins, "me", "old"),
            SubmittedLoginChange::New
        );
    }
}
