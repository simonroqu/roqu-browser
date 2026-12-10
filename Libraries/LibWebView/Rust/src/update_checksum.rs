/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Checks a downloaded update against the line of `sha256sum` that the release feed has for it.

use libcrypto_rust::{ShaHashKind, sha_digest};

#[derive(Debug, PartialEq)]
pub enum ChecksumError {
    BadChecksumFile,
    ChecksumMismatch,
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

pub fn verify_sha256sum(bytes: &[u8], sha256sum_line: &[u8]) -> Result<(), ChecksumError> {
    let expected = parse_sha256sum(sha256sum_line).ok_or(ChecksumError::BadChecksumFile)?;
    let actual = sha_digest(ShaHashKind::Sha256, bytes).map_err(|_| ChecksumError::ChecksumMismatch)?;
    if actual != expected {
        return Err(ChecksumError::ChecksumMismatch);
    }
    Ok(())
}
