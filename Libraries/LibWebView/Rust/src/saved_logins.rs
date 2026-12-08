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
    let logins = unsafe { ak::slice_from_raw_parts(logins, count) };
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

/// Why the keyring could not be read or written.
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum KeyringError {
    /// secret-tool (libsecret) is not installed.
    NotInstalled,
    /// secret-tool could not read or write the keyring, e.g. as it is locked and the user said no.
    Failed,
}

// On Linux and the BSDs, the saved logins are one item in the system keyring (Secret Service, e.g. GNOME Keyring), which
// keeps them encrypted. macOS keeps them in the keychain, Windows in a file that DPAPI encrypts.
#[cfg(target_os = "macos")]
pub use crate::saved_logins_macos::{read_keyring, write_keyring};
#[cfg(windows)]
pub use crate::saved_logins_windows::{read_keyring, write_keyring};

// ponytail: talks to the keyring through libsecret's secret-tool instead of D-Bus; link libsecret if that's too slow.
#[cfg(not(any(target_os = "macos", windows)))]
const KEYRING_ATTRIBUTES: [&str; 4] = ["application", "org.ladybird.Ladybird", "type", "saved-logins"];
#[cfg(not(any(target_os = "macos", windows)))]
const KEYRING_LABEL: &str = "--label=Roqu Browser saved logins";

/// The saved logins as their JSON, empty while there are none.
#[cfg(not(any(target_os = "macos", windows)))]
pub fn read_keyring() -> Result<Vec<u8>, KeyringError> {
    let output = std::process::Command::new("secret-tool")
        .arg("lookup")
        .args(KEYRING_ATTRIBUTES)
        .stdin(std::process::Stdio::null())
        .output()
        .map_err(|_| KeyringError::NotInstalled)?;
    if output.status.success() {
        return Ok(output.stdout);
    }
    // NB: secret-tool exits with 1 and says nothing when there's no item yet.
    if output.stdout.is_empty() && output.stderr.is_empty() {
        return Ok(Vec::new());
    }
    Err(KeyringError::Failed)
}

/// Replaces the saved logins with `json`.
#[cfg(not(any(target_os = "macos", windows)))]
pub fn write_keyring(json: &[u8]) -> Result<(), KeyringError> {
    use std::io::Write;
    let mut child = std::process::Command::new("secret-tool")
        .arg("store")
        .arg(KEYRING_LABEL)
        .args(KEYRING_ATTRIBUTES)
        .stdin(std::process::Stdio::piped())
        .stdout(std::process::Stdio::null())
        .stderr(std::process::Stdio::null())
        .spawn()
        .map_err(|_| KeyringError::NotInstalled)?;
    let written = child
        .stdin
        .take()
        .is_some_and(|mut stdin| stdin.write_all(json).is_ok());
    let succeeded = child.wait().is_ok_and(|status| status.success());
    if written && succeeded {
        Ok(())
    } else {
        Err(KeyringError::Failed)
    }
}

// PAM's helper that tells whether a password is that of the user who runs it, without root rights (it is set-uid).
const USER_PASSWORD_CHECKERS: [&str; 3] = ["/usr/bin/unix_chkpwd", "/usr/sbin/unix_chkpwd", "/sbin/unix_chkpwd"];

fn user_password_checker() -> Option<&'static str> {
    USER_PASSWORD_CHECKERS
        .into_iter()
        .find(|path| std::path::Path::new(path).exists())
}

/// Whether this system can check the user's password.
pub fn can_check_user_password() -> bool {
    user_password_checker().is_some()
}

/// Whether `password` is the password that the user logs in to this computer with, as PAM checks it. A wrong one takes
/// PAM a moment to answer, on purpose. Blocks until then.
pub fn check_user_password(password: &[u8]) -> bool {
    use std::io::Write;
    if password.is_empty() || password.contains(&0) {
        return false;
    }
    let Some(checker) = user_password_checker() else {
        return false;
    };
    // NB: unix_chkpwd checks only the user who runs it, and refuses another name.
    let Some(user) = std::env::var_os("USER").or_else(|| std::env::var_os("LOGNAME")) else {
        return false;
    };
    let Ok(mut child) = std::process::Command::new(checker)
        .arg(user)
        .arg("nonull")
        .stdin(std::process::Stdio::piped())
        .stdout(std::process::Stdio::null())
        .stderr(std::process::Stdio::null())
        .spawn()
    else {
        return false;
    };
    // NB: It reads the password up to a NUL, as pam_unix hands it over.
    let written = child
        .stdin
        .take()
        .is_some_and(|mut stdin| stdin.write_all(password).is_ok() && stdin.write_all(&[0]).is_ok());
    let succeeded = child.wait().is_ok_and(|status| status.success());
    written && succeeded
}

#[repr(u8)]
pub enum FfiKeyringResult {
    Ok,
    NotInstalled,
    Failed,
}

fn ffi_keyring_result(result: Result<(), KeyringError>) -> FfiKeyringResult {
    match result {
        Ok(()) => FfiKeyringResult::Ok,
        Err(KeyringError::NotInstalled) => FfiKeyringResult::NotInstalled,
        Err(KeyringError::Failed) => FfiKeyringResult::Failed,
    }
}

/// Reads the saved logins' JSON from the keyring into `on_json`, which gets empty bytes while there are none.
///
/// # Safety
/// `on_json` takes `context`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_read_saved_logins_keyring(
    context: *mut c_void,
    on_json: unsafe extern "C" fn(context: *mut c_void, json: FfiBytes),
) -> FfiKeyringResult {
    abort_on_panic(|| {
        let json = read_keyring();
        if let Ok(json) = &json {
            // SAFETY: The callback takes the context, and the bytes live for the call.
            unsafe { on_json(context, FfiBytes::from_slice(json)) };
        }
        ffi_keyring_result(json.map(|_| ()))
    })
}

/// # Safety
/// The bytes are valid for the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_write_saved_logins_keyring(json: FfiBytes) -> FfiKeyringResult {
    // SAFETY: The caller says so.
    abort_on_panic(|| ffi_keyring_result(write_keyring(unsafe { json.as_slice() })))
}

/// Asks the user to confirm who they are in Windows' security dialog, with `message` saying why. Blocks until the
/// user has answered; false where that isn't Windows.
///
/// # Safety
/// The bytes are valid for the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_verify_windows_user(message: FfiBytes) -> bool {
    // SAFETY: The caller says so.
    let message = unsafe { message.to_string_lossy() };
    abort_on_panic(|| verify_windows_user(&message))
}

#[cfg(windows)]
use crate::saved_logins_windows::verify_user as verify_windows_user;
#[cfg(not(windows))]
fn verify_windows_user(_message: &str) -> bool {
    false
}

#[unsafe(no_mangle)]
pub extern "C" fn webview_can_check_user_password() -> bool {
    abort_on_panic(can_check_user_password)
}

/// # Safety
/// The bytes are valid for the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_check_user_password(password: FfiBytes) -> bool {
    // SAFETY: The caller says so.
    abort_on_panic(|| check_user_password(unsafe { password.as_slice() }))
}

/// The logins as the password CSV that Chromium exports (`name,url,username,password,note`), which Chromium and its
/// forks, Firefox and its forks, Bitwarden and Roqu import. Logins without a web origin are left out.
pub fn login_csv(logins: &[Login<'_>]) -> String {
    // RFC 4180: every field quoted, a quote doubled.
    let field = |value: &str| format!("\"{}\"", value.replace('"', "\"\""));
    let mut csv = String::from("name,url,username,password,note\n");
    for login in logins {
        if !matches!(login.place.scheme, "http" | "https") || login.place.host_and_port.is_empty() {
            continue;
        }
        let url = format!("{}://{}/", login.place.scheme, login.place.host_and_port);
        csv += &[login.place.host_and_port, &url, login.username, login.password, ""]
            .map(field)
            .join(",");
        csv.push('\n');
    }
    csv
}

/// Writes `bytes` to a new file in `directory` that only the user can read, named `<stem>.<extension>`, or
/// `<stem> (2).<extension>` and so on if that exists. Never replaces a file.
pub fn write_new_private_file(
    directory: &std::path::Path,
    stem: &str,
    extension: &str,
    bytes: &[u8],
) -> std::io::Result<std::path::PathBuf> {
    use std::io::Write;
    #[cfg(unix)]
    use std::os::unix::fs::OpenOptionsExt;
    for number in 1.. {
        let name = match number {
            1 => format!("{stem}.{extension}"),
            _ => format!("{stem} ({number}).{extension}"),
        };
        let path = directory.join(name);
        let mut options = std::fs::OpenOptions::new();
        options.write(true).create_new(true);
        // NB: On Windows, a new file in the user's Downloads gets the folder's access list, the user's own.
        #[cfg(unix)]
        options.mode(0o600);
        match options.open(&path) {
            Ok(mut file) => {
                file.write_all(bytes)?;
                return Ok(path);
            }
            Err(error) if error.kind() == std::io::ErrorKind::AlreadyExists => continue,
            Err(error) => return Err(error),
        }
    }
    unreachable!()
}

/// Writes the logins as a password CSV (see `login_csv()`) to a new file in `directory` that only the user can read,
/// and gives `on_path` its path. Returns whether that worked.
///
/// # Safety
/// As for `webview_matching_saved_logins()`; the directory's bytes are valid for the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_export_saved_logins_csv(
    logins: *const FfiLogin,
    login_count: usize,
    directory: FfiBytes,
    context: *mut c_void,
    on_path: unsafe extern "C" fn(context: *mut c_void, path: FfiBytes),
) -> bool {
    abort_on_panic(|| {
        // SAFETY: The caller says so.
        let strings = unsafe { login_strings(logins, login_count) };
        // SAFETY: The caller says so.
        let directory = unsafe { directory.to_string_lossy() };
        let csv = login_csv(&logins_from(&strings));
        let Ok(path) = write_new_private_file(directory.as_ref(), "Roqu Browser passwords", "csv", csv.as_bytes())
        else {
            return false;
        };
        let path = path.to_string_lossy();
        // SAFETY: The callback takes the context, and the bytes live for the call.
        unsafe { on_path(context, FfiBytes::from_slice(path.as_bytes())) };
        true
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

    #[test]
    fn writes_a_password_csv() {
        let logins = [
            login(place("https", "accounts.bahn.de", "bahn.de"), "me", "a\"b,c\nd", 0),
            login(place("http", "192.168.1.1:8080", ""), "", "router", 0),
            login(place("", "", ""), "broken", "x", 0),
        ];
        assert_eq!(
            login_csv(&logins),
            "name,url,username,password,note\n\
             \"accounts.bahn.de\",\"https://accounts.bahn.de/\",\"me\",\"a\"\"b,c\nd\",\"\"\n\
             \"192.168.1.1:8080\",\"http://192.168.1.1:8080/\",\"\",\"router\",\"\"\n"
        );
    }

    #[test]
    fn writes_new_private_files_only() {
        use std::os::unix::fs::PermissionsExt;
        let directory = std::env::temp_dir().join(format!("roqu-saved-logins-test-{}", std::process::id()));
        std::fs::create_dir_all(&directory).unwrap();
        let first = write_new_private_file(&directory, "logins", "csv", b"one").unwrap();
        let second = write_new_private_file(&directory, "logins", "csv", b"two").unwrap();
        assert_eq!(first.file_name().unwrap(), "logins.csv");
        assert_eq!(second.file_name().unwrap(), "logins (2).csv");
        assert_eq!(std::fs::read(&first).unwrap(), b"one");
        assert_eq!(std::fs::metadata(&second).unwrap().permissions().mode() & 0o777, 0o600);
        std::fs::remove_dir_all(&directory).unwrap();
    }

    #[test]
    fn refuses_empty_or_cut_passwords_without_asking() {
        // NB: Never with a real password: a wrong one would count as a failed login of the user.
        assert!(!check_user_password(b""));
        assert!(!check_user_password(b"before\0after"));
    }
}
