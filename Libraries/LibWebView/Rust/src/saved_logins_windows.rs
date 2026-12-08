/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Windows: the saved logins are a file that DPAPI encrypts for the user, as Chromium and Edge keep theirs, and the user
//! confirms who they are in Windows' own security dialog.

use crate::saved_logins::KeyringError;
use std::ffi::c_void;
use std::os::windows::ffi::OsStrExt;
use std::path::PathBuf;

#[repr(C)]
struct DataBlob {
    length: u32,
    data: *mut u8,
}

#[repr(C)]
struct CredUiInfo {
    size: u32,
    parent: *mut c_void,
    message: *const u16,
    caption: *const u16,
    banner: *mut c_void,
}

#[link(name = "crypt32")]
unsafe extern "system" {
    fn CryptProtectData(
        data_in: *const DataBlob,
        description: *const u16,
        entropy: *const DataBlob,
        reserved: *mut c_void,
        prompt: *mut c_void,
        flags: u32,
        data_out: *mut DataBlob,
    ) -> i32;
    fn CryptUnprotectData(
        data_in: *const DataBlob,
        description: *mut *mut u16,
        entropy: *const DataBlob,
        reserved: *mut c_void,
        prompt: *mut c_void,
        flags: u32,
        data_out: *mut DataBlob,
    ) -> i32;
}

#[link(name = "kernel32")]
unsafe extern "system" {
    fn LocalFree(memory: *mut c_void) -> *mut c_void;
    fn CloseHandle(handle: *mut c_void) -> i32;
}

#[link(name = "credui")]
unsafe extern "system" {
    fn CredUIPromptForWindowsCredentialsW(
        ui_info: *const CredUiInfo,
        auth_error: u32,
        auth_package: *mut u32,
        in_auth_buffer: *const c_void,
        in_auth_buffer_size: u32,
        out_auth_buffer: *mut *mut c_void,
        out_auth_buffer_size: *mut u32,
        save: *mut i32,
        flags: u32,
    ) -> u32;
    fn CredUnPackAuthenticationBufferW(
        flags: u32,
        auth_buffer: *const c_void,
        auth_buffer_size: u32,
        user_name: *mut u16,
        user_name_length: *mut u32,
        domain_name: *mut u16,
        domain_name_length: *mut u32,
        password: *mut u16,
        password_length: *mut u32,
    ) -> i32;
}

#[link(name = "advapi32")]
unsafe extern "system" {
    fn LogonUserW(
        user_name: *const u16,
        domain: *const u16,
        password: *const u16,
        logon_type: u32,
        logon_provider: u32,
        token: *mut *mut c_void,
    ) -> i32;
}

#[link(name = "ole32")]
unsafe extern "system" {
    fn CoTaskMemFree(memory: *mut c_void);
}

const CRYPTPROTECT_UI_FORBIDDEN: u32 = 0x1;
const CREDUIWIN_ENUMERATE_CURRENT_USER: u32 = 0x200;
// NB: Decrypts the password where the dialog protected it.
const CRED_PACK_PROTECTED_CREDENTIALS: u32 = 0x1;
const LOGON32_LOGON_NETWORK: u32 = 3;
const LOGON32_PROVIDER_DEFAULT: u32 = 0;

fn wide(string: &str) -> Vec<u16> {
    std::ffi::OsStr::new(string).encode_wide().chain([0]).collect()
}

/// Overwrites what held a password, in a way the compiler keeps.
fn wipe<T: Copy + Default>(memory: &mut [T]) {
    for value in memory {
        // SAFETY: The reference is valid.
        unsafe { std::ptr::write_volatile(value, T::default()) };
    }
}

fn keyring_path() -> Option<PathBuf> {
    Some(
        PathBuf::from(std::env::var_os("LOCALAPPDATA")?)
            .join("Ladybird")
            .join("saved-logins.dat"),
    )
}

/// The saved logins as their JSON, empty while there are none.
pub fn read_keyring() -> Result<Vec<u8>, KeyringError> {
    let path = keyring_path().ok_or(KeyringError::Failed)?;
    let mut encrypted = match std::fs::read(path) {
        Ok(encrypted) => encrypted,
        Err(error) if error.kind() == std::io::ErrorKind::NotFound => return Ok(Vec::new()),
        Err(_) => return Err(KeyringError::Failed),
    };
    let data_in = DataBlob {
        length: u32::try_from(encrypted.len()).map_err(|_| KeyringError::Failed)?,
        data: encrypted.as_mut_ptr(),
    };
    let mut data_out = DataBlob {
        length: 0,
        data: std::ptr::null_mut(),
    };
    // SAFETY: The blobs are valid; Windows allocates the output, which is freed below.
    let decrypted = unsafe {
        CryptUnprotectData(
            &raw const data_in,
            std::ptr::null_mut(),
            std::ptr::null(),
            std::ptr::null_mut(),
            std::ptr::null_mut(),
            CRYPTPROTECT_UI_FORBIDDEN,
            &raw mut data_out,
        )
    };
    if decrypted == 0 {
        return Err(KeyringError::Failed);
    }
    // SAFETY: Windows gave this many bytes.
    let json = unsafe { ak::slice_from_raw_parts_mut(data_out.data, data_out.length as usize) };
    let result = json.to_vec();
    wipe(json);
    // SAFETY: Windows allocated it with LocalAlloc.
    unsafe { LocalFree(data_out.data.cast()) };
    Ok(result)
}

/// Replaces the saved logins with `json`.
pub fn write_keyring(json: &[u8]) -> Result<(), KeyringError> {
    let path = keyring_path().ok_or(KeyringError::Failed)?;
    let data_in = DataBlob {
        length: u32::try_from(json.len()).map_err(|_| KeyringError::Failed)?,
        data: json.as_ptr().cast_mut(),
    };
    let mut data_out = DataBlob {
        length: 0,
        data: std::ptr::null_mut(),
    };
    let description = wide("Roqu Browser saved logins");
    // SAFETY: The blobs are valid, and DPAPI only reads the input; Windows allocates the output, freed below.
    let encrypted = unsafe {
        CryptProtectData(
            &raw const data_in,
            description.as_ptr(),
            std::ptr::null(),
            std::ptr::null_mut(),
            std::ptr::null_mut(),
            CRYPTPROTECT_UI_FORBIDDEN,
            &raw mut data_out,
        )
    };
    if encrypted == 0 {
        return Err(KeyringError::Failed);
    }
    // SAFETY: Windows gave this many bytes.
    let bytes = unsafe { ak::slice_from_raw_parts(data_out.data, data_out.length as usize) }.to_vec();
    // SAFETY: Windows allocated it with LocalAlloc.
    unsafe { LocalFree(data_out.data.cast()) };

    // Written next to it first, so a crash never leaves half a file.
    let written = path
        .parent()
        .is_some_and(|directory| std::fs::create_dir_all(directory).is_ok())
        && {
            let temporary = path.with_extension("dat.new");
            std::fs::write(&temporary, &bytes).is_ok() && std::fs::rename(&temporary, &path).is_ok()
        };
    if written { Ok(()) } else { Err(KeyringError::Failed) }
}

/// Asks the user to confirm who they are in Windows' security dialog, with `message` saying why, and checks the
/// password they give with Windows. Blocks until the user has answered.
// ponytail: Windows' credential dialog checked with LogonUser, as Chromium did before Windows Hello; a user who only
// signs in with a Windows Hello PIN or fingerprint has to use the account's password here. Windows Hello needs WinRT's
// UserConsentVerifier.
pub fn verify_user(message: &str) -> bool {
    let (message, caption) = (wide(message), wide("Roqu Browser"));
    let ui_info = CredUiInfo {
        size: size_of::<CredUiInfo>() as u32,
        parent: std::ptr::null_mut(),
        message: message.as_ptr(),
        caption: caption.as_ptr(),
        banner: std::ptr::null_mut(),
    };
    let mut auth_package = 0u32;
    let mut out_buffer: *mut c_void = std::ptr::null_mut();
    let mut out_size = 0u32;
    let mut save = 0i32;
    // SAFETY: All pointers are valid; Windows allocates the output buffer, which is freed below.
    let answered = unsafe {
        CredUIPromptForWindowsCredentialsW(
            &raw const ui_info,
            0,
            &raw mut auth_package,
            std::ptr::null(),
            0,
            &raw mut out_buffer,
            &raw mut out_size,
            &raw mut save,
            CREDUIWIN_ENUMERATE_CURRENT_USER,
        )
    };
    if answered != 0 || out_buffer.is_null() {
        return false;
    }

    let mut user = [0u16; 514];
    let mut domain = [0u16; 338];
    let mut password = [0u16; 514];
    let (mut user_length, mut domain_length, mut password_length) =
        (user.len() as u32, domain.len() as u32, password.len() as u32);
    // SAFETY: The buffers are as long as their lengths say.
    let unpacked = unsafe {
        CredUnPackAuthenticationBufferW(
            CRED_PACK_PROTECTED_CREDENTIALS,
            out_buffer,
            out_size,
            user.as_mut_ptr(),
            &raw mut user_length,
            domain.as_mut_ptr(),
            &raw mut domain_length,
            password.as_mut_ptr(),
            &raw mut password_length,
        )
    };
    // SAFETY: It is the buffer Windows gave, out_size bytes long; it can hold the password.
    unsafe {
        wipe(ak::slice_from_raw_parts_mut(out_buffer.cast::<u8>(), out_size as usize));
        CoTaskMemFree(out_buffer);
    }

    let mut verified = false;
    if unpacked != 0 {
        // NB: The name can come as DOMAIN\user, with the domain empty.
        let user_end = user.iter().position(|&c| c == 0).unwrap_or(user.len());
        let (domain_part, user_part): (Vec<u16>, Vec<u16>) =
            match user[..user_end].iter().position(|&c| c == u16::from(b'\\')) {
                Some(split) => (
                    user[..split].iter().copied().chain([0]).collect(),
                    user[split + 1..user_end].iter().copied().chain([0]).collect(),
                ),
                None => (domain.to_vec(), user[..user_end].iter().copied().chain([0]).collect()),
            };
        let mut token: *mut c_void = std::ptr::null_mut();
        // SAFETY: The strings end with a NUL.
        verified = unsafe {
            LogonUserW(
                user_part.as_ptr(),
                domain_part.as_ptr(),
                password.as_ptr(),
                LOGON32_LOGON_NETWORK,
                LOGON32_PROVIDER_DEFAULT,
                &raw mut token,
            )
        } != 0;
        if !token.is_null() {
            // SAFETY: LogonUser gave it.
            unsafe { CloseHandle(token) };
        }
    }
    wipe(&mut password);
    verified
}
