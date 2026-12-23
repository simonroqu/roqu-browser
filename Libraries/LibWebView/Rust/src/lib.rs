/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#[cfg(feature = "allocator")]
extern crate ladybird_allocator;

#[path = "../../../RustDemangle.rs"]
mod rust_demangle;

#[path = "../../../RustPanic.rs"]
mod rust_panic;

#[cfg(target_os = "linux")]
pub mod appimage_update;
pub mod authenticator;
pub mod authenticator_ffi;
pub mod cbor;
pub mod ceremony;
pub mod client_data;
pub mod ffi_bytes;
pub mod flow;
pub mod hybrid;
pub mod passkey_vault;
pub mod pretty_print;
pub mod qr_code;
pub mod saved_logins;
#[cfg(target_os = "macos")]
mod saved_logins_macos;
#[cfg(windows)]
mod saved_logins_windows;
pub mod security_key;
pub mod web_extensions;
pub mod spelling;
pub mod translation;
#[cfg(any(target_os = "linux", windows))]
pub mod update_checksum;
#[cfg(windows)]
pub mod windows_update;
