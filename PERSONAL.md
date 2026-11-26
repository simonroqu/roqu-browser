# Eigene Änderungen (Branch `personal`)

Jedes Feature ist ein eigener Commit. Wird ein Feature später erweitert, kommen die weiteren Commit-IDs zum selben Eintrag dazu.
Änderungen an dieser Liste sind eigene Commits und stehen nicht in der Liste.

## Stand
- **Basis (upstream master):** `629fbe9f` vom 2026-11-26
- **Zuletzt geprüftes Release:** `2026.47.8`

## Features

### Userscripts (document-start)
- **Commits:** `31206e77`
- **Was:** Lädt `*.user.js` aus `~/.config/Ladybird/Profiles/<Profil>/UserScripts/` und führt jedes Script, dessen `@match`/`@include` zur URL passt, im Realm der Seite aus, bevor die Scripts der Seite starten (wie Tampermonkey mit `@run-at document-start`, `@grant none`).
- **Wofür:** Twitch-Adblock mit `vaft.user.js` aus `pixeltris/TwitchAdSolutions`.
- **Dateien:** `Libraries/LibWeb/Page/UserScripts.{h,cpp}` (neu), `Libraries/LibWeb/DOM/Document.cpp` (Hook), `Services/WebContent/WebContentServer.ipc` + `ConnectionFromClient.{h,cpp}` (IPC `set_user_scripts`), `Libraries/LibWebView/Application.cpp` (Dateien lesen), `Tests/LibWeb/TestUserScripts.cpp` (Test).
- **Grenzen:** Neue oder geänderte Scripts erst nach Browser-Neustart aktiv. `@match` ist ein einfaches Glob über die ganze URL. Keine `GM_*`-APIs, keine isolierte Welt.
- **Test:** `Build/release/bin/TestLibWeb match_patterns`

## Lokale Build-Fixes

### Rust-Deprecations nicht als Fehler
- **Commits:** `4628a179`
- **Was:** `-Adeprecated` in `Meta/CMake/rust_crate.cmake`, weil das System-Rust (1.99) neuer ist als das in `rust-toolchain.toml` festgelegte (1.98).
- **Entfernen,** sobald die Versionen wieder passen.
