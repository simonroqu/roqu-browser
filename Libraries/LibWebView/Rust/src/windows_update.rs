/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Saves the downloaded installer of a newer release, which the browser runs once it quits for the restart.

use std::io::Write;
use std::path::Path;

use crate::ffi_bytes::FfiBytes;
use crate::rust_panic::abort_on_panic;
use crate::update_checksum::{ChecksumError, verify_sha256sum};

#[derive(Debug, PartialEq)]
pub enum SaveError {
    BadChecksumFile,
    ChecksumMismatch,
    NotAnInstaller,
    WriteFailed,
}

/// Verifies `installer` and writes it to `target` under another name first, so that `target` is never half written.
pub fn save(target: &Path, installer: &[u8], sha256sum_line: &[u8]) -> Result<(), SaveError> {
    verify_sha256sum(installer, sha256sum_line).map_err(|error| match error {
        ChecksumError::BadChecksumFile => SaveError::BadChecksumFile,
        ChecksumError::ChecksumMismatch => SaveError::ChecksumMismatch,
    })?;
    // A Windows executable starts with the MS-DOS header.
    if !installer.starts_with(b"MZ") {
        return Err(SaveError::NotAnInstaller);
    }

    let directory = target.parent().ok_or(SaveError::WriteFailed)?;
    let temporary = target.with_extension("download");
    let written = (|| -> std::io::Result<()> {
        std::fs::create_dir_all(directory)?;
        let mut file = std::fs::File::create(&temporary)?;
        file.write_all(installer)?;
        file.sync_all()?;
        drop(file);
        std::fs::rename(&temporary, target)
    })();
    if written.is_err() {
        let _ = std::fs::remove_file(&temporary);
        return Err(SaveError::WriteFailed);
    }
    Ok(())
}

#[repr(u8)]
pub enum FfiWindowsUpdateSaveResult {
    Saved,
    BadChecksumFile,
    ChecksumMismatch,
    NotAnInstaller,
    WriteFailed,
}

/// # Safety
/// The bytes live for the call. `target` is a path in UTF-8.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn webview_save_windows_update(
    target: FfiBytes,
    installer: FfiBytes,
    sha256sum_line: FfiBytes,
) -> FfiWindowsUpdateSaveResult {
    abort_on_panic(|| {
        // SAFETY: The caller says so.
        let (target, installer, sha256sum_line) =
            unsafe { (target.as_slice(), installer.as_slice(), sha256sum_line.as_slice()) };
        let Ok(target) = std::str::from_utf8(target) else {
            return FfiWindowsUpdateSaveResult::WriteFailed;
        };
        match save(Path::new(target), installer, sha256sum_line) {
            Ok(()) => FfiWindowsUpdateSaveResult::Saved,
            Err(SaveError::BadChecksumFile) => FfiWindowsUpdateSaveResult::BadChecksumFile,
            Err(SaveError::ChecksumMismatch) => FfiWindowsUpdateSaveResult::ChecksumMismatch,
            Err(SaveError::NotAnInstaller) => FfiWindowsUpdateSaveResult::NotAnInstaller,
            Err(SaveError::WriteFailed) => FfiWindowsUpdateSaveResult::WriteFailed,
        }
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use libcrypto_rust::{ShaHashKind, sha_digest};

    #[test]
    fn saves_only_a_matching_installer() {
        let installer = b"MZ the rest of an installer";
        let digest = sha_digest(ShaHashKind::Sha256, installer).unwrap();
        let hex: String = digest.iter().map(|byte| format!("{byte:02x}")).collect();
        let line = format!("{hex}  roqu-browser-2026.50.0.2-Windows-x86_64.exe\n");

        let directory = std::env::temp_dir().join(format!("roqu-windows-update-test-{}", std::process::id()));
        let target = directory.join("setup.exe");

        assert_eq!(
            save(&target, b"MZ something else", line.as_bytes()),
            Err(SaveError::ChecksumMismatch)
        );
        assert_eq!(save(&target, installer, b"not a checksum"), Err(SaveError::BadChecksumFile));
        assert!(!target.exists());

        assert_eq!(save(&target, installer, line.as_bytes()), Ok(()));
        assert_eq!(std::fs::read(&target).unwrap(), installer);
        assert!(!directory.join("setup.download").exists());

        std::fs::remove_dir_all(&directory).unwrap();
    }
}
