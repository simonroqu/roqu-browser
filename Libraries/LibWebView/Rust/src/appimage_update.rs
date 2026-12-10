/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Puts a downloaded AppImage of a newer release in place of the one that runs. The running one stays mounted, so it
//! keeps working until the browser restarts.

use std::ffi::OsStr;
use std::io::Write;
use std::os::unix::ffi::OsStrExt;
use std::os::unix::fs::PermissionsExt;
use std::path::Path;

use libcrypto_rust::{ShaHashKind, sha_digest};

use crate::ffi_bytes::FfiBytes;
use crate::rust_panic::abort_on_panic;

#[derive(Debug, PartialEq)]
pub enum InstallError {
    BadChecksumFile,
    ChecksumMismatch,
    NotAnAppImage,
    WriteFailed,
}

/// The SHA-256 that a line of `sha256sum` names, as bytes.
fn parse_sha256sum(line: &[u8]) -> Option<[u8; 32]> {
    let hex = line.get(..64)?;
    let mut digest = [0u8; 32];
    for (byte, pair) in digest.iter_mut().zip(hex.chunks(2)) {
        *byte = u8::from_str_radix(std::str::from_utf8(pair).ok()?, 16).ok()?;
    }
    Some(digest)
}

/// Checks `appimage` against `sha256sum_line` without writing anything.
pub fn verify(appimage: &[u8], sha256sum_line: &[u8]) -> Result<(), InstallError> {
    let expected = parse_sha256sum(sha256sum_line).ok_or(InstallError::BadChecksumFile)?;
    let actual = sha_digest(ShaHashKind::Sha256, appimage).map_err(|_| InstallError::ChecksumMismatch)?;
    if actual != expected {
        return Err(InstallError::ChecksumMismatch);
    }
    // An AppImage is an ELF executable with the file system image appended.
    if !appimage.starts_with(b"\x7fELF") {
        return Err(InstallError::NotAnAppImage);
    }
    Ok(())
}

/// Verifies `appimage` and renames it over `target`, so that `target` is never half written.
pub fn install(target: &Path, appimage: &[u8], sha256sum_line: &[u8]) -> Result<(), InstallError> {
    verify(appimage, sha256sum_line)?;

    let directory = target.parent().ok_or(InstallError::WriteFailed)?;
    let mut temporary_name = OsStr::new(".").to_os_string();
    temporary_name.push(target.file_name().ok_or(InstallError::WriteFailed)?);
    temporary_name.push(".update");
    let temporary = directory.join(temporary_name);

    let written = (|| -> std::io::Result<()> {
        let mut file = std::fs::File::create(&temporary)?;
        file.write_all(appimage)?;
        let mode = std::fs::metadata(target).map_or(0o755, |metadata| metadata.permissions().mode() | 0o111);
        file.set_permissions(std::fs::Permissions::from_mode(mode))?;
        file.sync_all()?;
        std::fs::rename(&temporary, target)
    })();
    if written.is_err() {
        let _ = std::fs::remove_file(&temporary);
        return Err(InstallError::WriteFailed);
    }
    Ok(())
}

#[repr(u8)]
pub enum FfiAppImageInstallResult {
    Installed,
    BadChecksumFile,
    ChecksumMismatch,
    NotAnAppImage,
    WriteFailed,
}

/// # Safety
/// The bytes live for the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_install_appimage_update(
    target: FfiBytes,
    appimage: FfiBytes,
    sha256sum_line: FfiBytes,
) -> FfiAppImageInstallResult {
    abort_on_panic(|| {
        // SAFETY: The caller says so.
        let (target, appimage, sha256sum_line) =
            unsafe { (target.as_slice(), appimage.as_slice(), sha256sum_line.as_slice()) };
        match install(Path::new(OsStr::from_bytes(target)), appimage, sha256sum_line) {
            Ok(()) => FfiAppImageInstallResult::Installed,
            Err(InstallError::BadChecksumFile) => FfiAppImageInstallResult::BadChecksumFile,
            Err(InstallError::ChecksumMismatch) => FfiAppImageInstallResult::ChecksumMismatch,
            Err(InstallError::NotAnAppImage) => FfiAppImageInstallResult::NotAnAppImage,
            Err(InstallError::WriteFailed) => FfiAppImageInstallResult::WriteFailed,
        }
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn installs_only_a_matching_appimage() {
        let appimage = b"\x7fELF the rest of an AppImage";
        let digest = sha_digest(ShaHashKind::Sha256, appimage).unwrap();
        let hex: String = digest.iter().map(|byte| format!("{byte:02x}")).collect();
        let line = format!("{hex}  roqu-browser-2026.50.0.2-Linux-x86_64.AppImage\n");

        let directory = std::env::temp_dir().join(format!("roqu-appimage-update-test-{}", std::process::id()));
        std::fs::create_dir_all(&directory).unwrap();
        let target = directory.join("Roqu.AppImage");
        std::fs::write(&target, b"old").unwrap();

        assert_eq!(
            install(&target, b"\x7fELF something else", line.as_bytes()),
            Err(InstallError::ChecksumMismatch)
        );
        assert_eq!(
            install(&target, appimage, b"not a checksum"),
            Err(InstallError::BadChecksumFile)
        );
        assert_eq!(std::fs::read(&target).unwrap(), b"old");

        assert_eq!(install(&target, appimage, line.as_bytes()), Ok(()));
        assert_eq!(std::fs::read(&target).unwrap(), appimage);
        assert_ne!(std::fs::metadata(&target).unwrap().permissions().mode() & 0o111, 0);
        assert!(!directory.join(".Roqu.AppImage.update").exists());

        std::fs::remove_dir_all(&directory).unwrap();
    }
}
