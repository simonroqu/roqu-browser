/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! macOS: the saved logins are one generic password item of the user's login keychain, which keeps them encrypted.

use crate::saved_logins::KeyringError;
use std::ffi::c_void;

type CFTypeRef = *const c_void;

/// The callbacks that Core Foundation's dictionaries of its own objects use, which only the framework reads.
#[repr(C)]
struct CFDictionaryCallBacks {
    _private: [u8; 0],
}

#[link(name = "CoreFoundation", kind = "framework")]
unsafe extern "C" {
    static kCFTypeDictionaryKeyCallBacks: CFDictionaryCallBacks;
    static kCFTypeDictionaryValueCallBacks: CFDictionaryCallBacks;
    static kCFBooleanTrue: CFTypeRef;
    fn CFDictionaryCreate(
        allocator: CFTypeRef,
        keys: *const CFTypeRef,
        values: *const CFTypeRef,
        count: isize,
        key_callbacks: *const CFDictionaryCallBacks,
        value_callbacks: *const CFDictionaryCallBacks,
    ) -> CFTypeRef;
    fn CFStringCreateWithBytes(
        allocator: CFTypeRef,
        bytes: *const u8,
        length: isize,
        encoding: u32,
        is_external_representation: u8,
    ) -> CFTypeRef;
    fn CFDataCreate(allocator: CFTypeRef, bytes: *const u8, length: isize) -> CFTypeRef;
    fn CFDataGetBytePtr(data: CFTypeRef) -> *const u8;
    fn CFDataGetLength(data: CFTypeRef) -> isize;
    fn CFRelease(object: CFTypeRef);
}

#[link(name = "Security", kind = "framework")]
unsafe extern "C" {
    static kSecClass: CFTypeRef;
    static kSecClassGenericPassword: CFTypeRef;
    static kSecAttrService: CFTypeRef;
    static kSecAttrAccount: CFTypeRef;
    static kSecAttrLabel: CFTypeRef;
    static kSecValueData: CFTypeRef;
    static kSecReturnData: CFTypeRef;
    static kSecMatchLimit: CFTypeRef;
    static kSecMatchLimitOne: CFTypeRef;
    fn SecItemCopyMatching(query: CFTypeRef, result: *mut CFTypeRef) -> i32;
    fn SecItemAdd(attributes: CFTypeRef, result: *mut CFTypeRef) -> i32;
    fn SecItemUpdate(query: CFTypeRef, changes: CFTypeRef) -> i32;
}

const ERR_SEC_SUCCESS: i32 = 0;
const ERR_SEC_ITEM_NOT_FOUND: i32 = -25300;
const CF_STRING_ENCODING_UTF8: u32 = 0x0800_0100;

/// A Core Foundation object that this side owns.
struct Owned(CFTypeRef);

impl Drop for Owned {
    fn drop(&mut self) {
        if !self.0.is_null() {
            // SAFETY: This side owns it.
            unsafe { CFRelease(self.0) };
        }
    }
}

fn cf_string(string: &str) -> Owned {
    // SAFETY: The bytes live for the call.
    Owned(unsafe {
        CFStringCreateWithBytes(
            std::ptr::null(),
            string.as_ptr(),
            string.len() as isize,
            CF_STRING_ENCODING_UTF8,
            0,
        )
    })
}

fn cf_data(bytes: &[u8]) -> Owned {
    // SAFETY: The bytes live for the call.
    Owned(unsafe { CFDataCreate(std::ptr::null(), bytes.as_ptr(), bytes.len() as isize) })
}

fn cf_dictionary(entries: &[(CFTypeRef, CFTypeRef)]) -> Owned {
    let keys: Vec<CFTypeRef> = entries.iter().map(|entry| entry.0).collect();
    let values: Vec<CFTypeRef> = entries.iter().map(|entry| entry.1).collect();
    // SAFETY: The keys and values are Core Foundation objects, which the dictionary retains.
    Owned(unsafe {
        CFDictionaryCreate(
            std::ptr::null(),
            keys.as_ptr(),
            values.as_ptr(),
            entries.len() as isize,
            &raw const kCFTypeDictionaryKeyCallBacks,
            &raw const kCFTypeDictionaryValueCallBacks,
        )
    })
}

// The item: service and account as Roqu's saved logins were always named in the Secret Service on Linux.
const SERVICE: &str = "org.ladybird.Ladybird";
const ACCOUNT: &str = "saved-logins";
const LABEL: &str = "Roqu Browser saved logins";

/// The saved logins as their JSON, empty while there are none.
pub fn read_keyring() -> Result<Vec<u8>, KeyringError> {
    let (service, account) = (cf_string(SERVICE), cf_string(ACCOUNT));
    // SAFETY: The constants are those of the frameworks.
    let query = unsafe {
        cf_dictionary(&[
            (kSecClass, kSecClassGenericPassword),
            (kSecAttrService, service.0),
            (kSecAttrAccount, account.0),
            (kSecReturnData, kCFBooleanTrue),
            (kSecMatchLimit, kSecMatchLimitOne),
        ])
    };
    let mut result: CFTypeRef = std::ptr::null();
    // SAFETY: The query is a dictionary; the result is ours to release.
    let status = unsafe { SecItemCopyMatching(query.0, &raw mut result) };
    let result = Owned(result);
    match status {
        ERR_SEC_SUCCESS if !result.0.is_null() => {
            // SAFETY: With kSecReturnData, the result is the item's data.
            let bytes =
                unsafe { ak::slice_from_raw_parts(CFDataGetBytePtr(result.0), CFDataGetLength(result.0) as usize) };
            Ok(bytes.to_vec())
        }
        ERR_SEC_ITEM_NOT_FOUND => Ok(Vec::new()),
        _ => Err(KeyringError::Failed),
    }
}

/// Replaces the saved logins with `json`.
pub fn write_keyring(json: &[u8]) -> Result<(), KeyringError> {
    let (service, account, label, data) = (cf_string(SERVICE), cf_string(ACCOUNT), cf_string(LABEL), cf_data(json));
    // SAFETY: The constants are those of the frameworks.
    let (query, changes, item) = unsafe {
        (
            cf_dictionary(&[
                (kSecClass, kSecClassGenericPassword),
                (kSecAttrService, service.0),
                (kSecAttrAccount, account.0),
            ]),
            cf_dictionary(&[(kSecValueData, data.0)]),
            cf_dictionary(&[
                (kSecClass, kSecClassGenericPassword),
                (kSecAttrService, service.0),
                (kSecAttrAccount, account.0),
                (kSecAttrLabel, label.0),
                (kSecValueData, data.0),
            ]),
        )
    };
    // SAFETY: Both are dictionaries.
    let status = match unsafe { SecItemUpdate(query.0, changes.0) } {
        // SAFETY: The item is a dictionary, and no result is asked for.
        ERR_SEC_ITEM_NOT_FOUND => unsafe { SecItemAdd(item.0, std::ptr::null_mut()) },
        status => status,
    };
    if status == ERR_SEC_SUCCESS {
        Ok(())
    } else {
        Err(KeyringError::Failed)
    }
}
