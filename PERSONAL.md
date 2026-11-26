# Eigene Änderungen (Branch `personal`)

Jedes Feature ist ein eigener Commit. Wird ein Feature später erweitert, kommen die weiteren Commit-IDs zum selben Eintrag dazu.
Änderungen an dieser Liste sind eigene Commits und stehen nicht in der Liste.

## Stand
- **Basis (upstream master):** `3122cdb3` vom 2026-11-26
- **Zuletzt geprüftes Release:** `2026.47.8`

## Features

### Userscripts (document-start)
- **Commits:** `9a6a3350`
- **Was:** Lädt `*.user.js` aus `~/.config/Ladybird/Profiles/<Profil>/UserScripts/` (eigener Build: Profil `developer`) und führt jedes Script, dessen `@match`/`@include` zur URL passt, im Realm der Seite aus, bevor die Scripts der Seite starten (wie Tampermonkey mit `@run-at document-start`, `@grant none`).
- **Wofür:** Twitch-Adblock mit `vaft.user.js` aus `pixeltris/TwitchAdSolutions`.
- **Dateien:** `Libraries/LibWeb/Page/UserScripts.{h,cpp}` (neu), `Libraries/LibWeb/DOM/Document.cpp` (Hook), `Services/WebContent/WebContentServer.ipc` + `ConnectionFromClient.{h,cpp}` (IPC `set_user_scripts`), `Libraries/LibWebView/Application.cpp` (Dateien lesen), `Tests/LibWeb/TestUserScripts.cpp` (Test).
- **Grenzen:** Neue oder geänderte Scripts erst nach Browser-Neustart aktiv. `@match` ist ein einfaches Glob über die ganze URL. Keine `GM_*`-APIs, keine isolierte Welt.
- **Test:** `Build/release/bin/TestLibWeb match_patterns`

### Schwebendes Adressfeld (wie Zen)
- **Commits:** `ef3430a1`
- **Was:** Sobald man in die Adressleiste klickt (oder Ctrl+L), gleitet das Feld animiert von seinem Platz in die Mitte des Fensters (720 px breit, ¼ der Fensterhöhe von oben), Vorschläge direkt darunter. Der Rest des Fensters wird weich abgedunkelt, die aktuelle Seite bleibt im Hintergrund sichtbar. Escape, Enter oder Klick daneben: Feld gleitet zurück.
- **Dateien:** `UI/Qt/WindowToolbar.{cpp,h}` (`FieldBackdrop`, `move_field_panel`, `update_field_panel`).
- **Einstellbar:** `FLOATING_FIELD_WIDTH`, `FLOATING_FIELD_TOP_FRACTION`, `FLOATING_FIELD_BACKDROP_ALPHA`, `FLOATING_FIELD_ANIMATION_DURATION_MS` oben in `WindowToolbar.cpp`.
- **Hintergrund:** Unter Linux liegt die Seite in einem eigenen Vulkan-Fenster über der UI. Solange die Abdunkelung sichtbar ist, zeichnet Qt die Seite selbst (`add_floating_surface`), sonst wäre das Feld unsichtbar.
- **Grenzen:** Während das Feld offen ist, kann ein Video im Hintergrund etwas ruckeln.

### Neuer Tab erst bei Enter
- **Commits:** `d9ee69b0`
- **Braucht:** Schwebendes Adressfeld.
- **Was:** Ctrl+T / „+“ öffnet keinen Tab sofort, sondern das leere schwebende Feld über der aktuellen Seite. Enter öffnet den neuen Tab mit der Eingabe, Escape oder Klick daneben öffnet keinen.
- **Dateien:** `UI/Qt/Tab.{cpp,h}` (`start_new_tab_entry`, `end_new_tab_entry`), `UI/Qt/BrowserWindow.cpp` (`open_new_tab`).
- **Grenzen:** Der neue Tab lädt kurz die Neuer-Tab-Seite, bevor er zum Ziel geht. Ist im Fenster noch keine Seite geladen, öffnet „Neuer Tab“ wie bisher sofort.

## Lokale Build-Fixes

### Rust-Deprecations nicht als Fehler
- **Commits:** `a2070d6d`
- **Was:** `-Adeprecated` in `Meta/CMake/rust_crate.cmake`, weil das System-Rust (1.99) neuer ist als das in `rust-toolchain.toml` festgelegte (1.98).
- **Entfernen,** sobald die Versionen wieder passen.
