# Eigene Änderungen (Branch `personal`)

Jedes Feature ist ein eigener Commit. Wird ein Feature später erweitert, kommen die weiteren Commit-IDs zum selben Eintrag dazu.
Änderungen an dieser Liste sind eigene Commits und stehen nicht in der Liste.

## Stand
- **Basis (upstream master):** `0b93fb89` vom 2026-11-30
- **Zuletzt geprüftes Release:** `2026.48.2`

## Features

### Userscripts (document-start)
- **Commits:** `ac294439`, `e2afc205`, `0cbd1ce3`
- **Was:** Lädt `*.user.js` aus `~/.config/Ladybird/Profiles/<Profil>/UserScripts/` (eigener Build: Profil `developer`) und führt jedes Script, dessen `@match`/`@include` zur URL passt, im Realm der Seite aus, bevor die Scripts der Seite starten (wie Tampermonkey mit `@run-at document-start`, `@grant none`).
- **Echter Klick:** Während die Userscripts starten, gibt es `window.ladybirdTrustedClick(element)`: klickt die Mitte des Elements über die normale Eingabe der Seite, die Ereignisse sind also `isTrusted` (YouTube ignoriert andere Klicks). Danach wird es wieder gelöscht; Scripts müssen es in einer Funktion festhalten (ein `const` auf oberster Ebene wäre global und für die Seite sichtbar). Nur im obersten Dokument, nicht in iframes.
- **Wofür:** Twitch-Adblock mit `vaft.user.js` aus `pixeltris/TwitchAdSolutions`.
- **Dateien:** `Libraries/LibWeb/Page/UserScripts.{h,cpp}` (neu), `Libraries/LibWeb/DOM/Document.cpp` (Hook), `Services/WebContent/WebContentServer.ipc` + `ConnectionFromClient.{h,cpp}` (IPC `set_user_scripts`), `Libraries/LibWebView/Application.cpp` (Dateien lesen), `Tests/LibWeb/TestUserScripts.cpp` (Test).
- **Grenzen:** Neue oder geänderte Scripts erst nach Browser-Neustart aktiv. `@match` ist ein einfaches Glob über die ganze URL. Keine `GM_*`-APIs, keine isolierte Welt.
- **Test:** `Build/release/bin/TestLibWeb match_patterns`

### Schwebendes Adressfeld (wie Zen)
- **Commits:** `a6648f76`, `e66d83c9`, `aa208df9`, `dfb78a0a`
- **Was:** Sobald man in die Adressleiste klickt (oder Ctrl+L), gleitet das Feld animiert von seinem Platz in die Mitte des Fensters (720 px breit, ¼ der Fensterhöhe von oben), Vorschläge direkt darunter. Der Rest des Fensters wird weich abgedunkelt, die aktuelle Seite bleibt im Hintergrund sichtbar. Escape, Enter oder Klick daneben: Feld gleitet zurück. Wechselt man in ein anderes Fenster, bleibt das Feld samt Eingabe stehen und man macht beim Zurückkommen dort weiter. Aussehen wie Zen: 14 px Innenabstand, Ecken mit 12 px Radius, Vorschläge 44 px hoch als „Titel — Adresse“, kein blauer Fokusrand.
- **Dateien:** `UI/Qt/WindowToolbar.{cpp,h}` (`FieldBackdrop`, `move_field_panel`, `update_field_panel`), `UI/Qt/LocationEdit.{cpp,h}` (`focusOutEvent`: Fensterwechsel parkt die Bearbeitung), `UI/Qt/Autocomplete.cpp` (Zeilen).
- **Einstellbar:** `FLOATING_FIELD_WIDTH`, `FLOATING_FIELD_TOP_FRACTION`, `FLOATING_FIELD_BACKDROP_ALPHA`, `FLOATING_FIELD_ANIMATION_DURATION_MS`, `FLOATING_FIELD_PADDING`, `FLOATING_FIELD_CORNER_RADIUS` oben in `WindowToolbar.cpp`; `ROW_HEIGHT` usw. oben in `Autocomplete.cpp`.
- **Hintergrund:** Unter Linux liegt die Seite in einem eigenen Vulkan-Fenster über der UI. Solange die Abdunkelung sichtbar ist, zeichnet Qt die Seite selbst (`add_floating_surface`), sonst wäre das Feld unsichtbar.
- **Grenzen:** Während das Feld offen ist, kann ein Video im Hintergrund etwas ruckeln.

### Meistbesuchte Seiten im Adressfeld
- **Commits:** `9f419376`, `58bf5ba6`
- **Braucht:** Schwebendes Adressfeld (ohne geht es auch, aber dann klappt die Liste unter der Leiste auf).
- **Was:** Sobald man ins Adressfeld klickt (oder Ctrl+L, Neuer Tab), stehen darunter die 5 Seiten mit der besten Frecency (häufig + kürzlich besucht, dieselbe Bewertung wie bei getippten Vorschlägen) aus den letzten 200 besuchten. Dasselbe, wenn man das Feld leert. Sobald man tippt, kommen die normalen Vorschläge. Keiner davon wird automatisch ausgewählt, Enter ohne Auswahl geht also zur Adresse im Feld. Weil immer Vorschläge offen sind, schließt ein einziges Escape alles (vorher zweimal).
- **Dateien:** `Libraries/LibWebView/AutocompleteRanker.{h,cpp}` (`rank_top_sites`), `Libraries/LibWebView/AutocompleteService.cpp` (leere Eingabe → Top-Seiten), `Libraries/LibWebView/Autocomplete.cpp` (leere Eingabe: nur Top-Seiten, max. 5), `Libraries/LibWebView/Omnibox.{h,cpp}` (`show_top_sites`), `Libraries/LibWebView/HistoryStore.cpp` (`list_entries` abbrechbar, sonst Absturz, wenn eine neue Abfrage die laufende abbricht), `UI/Qt/LocationEdit.cpp` (beim Fokussieren abfragen, Escape), `Tests/LibWebView/TestAutocompleteRanker.cpp` (Test).
- **Grenzen:** Nur die letzten 200 besuchten Seiten zählen; eine alte Lieblingsseite, die lange nicht besucht wurde, fehlt. Einzelne Unterseiten (z. B. ein Video) können auftauchen, Seiten werden nicht zu Domains zusammengefasst.
- **Test:** `cd Tests/LibWebView && ../../Build/release/bin/TestLibWebView top_sites`

### Neuer Tab erst bei Enter
- **Commits:** `8cf04761`
- **Braucht:** Schwebendes Adressfeld.
- **Was:** Ctrl+T / „+“ öffnet keinen Tab sofort, sondern das leere schwebende Feld über der aktuellen Seite. Enter öffnet den neuen Tab mit der Eingabe, Escape oder Klick daneben öffnet keinen.
- **Dateien:** `UI/Qt/Tab.{cpp,h}` (`start_new_tab_entry`, `end_new_tab_entry`), `UI/Qt/BrowserWindow.cpp` (`open_new_tab`).
- **Grenzen:** Der neue Tab lädt kurz die Neuer-Tab-Seite, bevor er zum Ziel geht. Ist im Fenster noch keine Seite geladen, öffnet „Neuer Tab“ wie bisher sofort.

### Seitenleiste „Everything in sidebar“ auch rechts
- **Commits:** `af69f403`
- **Was:** Die Einstellung „Sidebar position“ gilt auch im Modus „Everything in sidebar“ (vorher immer links). Die Leiste sitzt dann rechts, innen bleibt der Aufbau wie links (oben Ladybird-Knopf + Zurück/Vor/Neu laden, unten Umschalter in der Ecke).
- **Dateien:** `UI/Qt/BrowserWindow.cpp` (Position nicht mehr erzwungen), `UI/Qt/TabBar.{cpp,h}` (`has_right_sidebar_layout()`: innerer Aufbau vs. Geometrie), `Base/res/ladybird/about-pages/settings/tabs.js` (Auswahl sichtbar), `Libraries/LibWebView/Settings.h` (Kommentar).
- **Grenzen:** Auf der rechten Seite gleitet die Leiste beim Auf-/Zuklappen nicht, sie springt.

### Eingeklappte Seitenleiste ohne obere Leiste
- **Commits:** `d6d56664`, `38c9b2be`
- **Braucht:** Schwebendes Adressfeld (für Ctrl+L / Neuer Tab ohne Leiste).
- **Was:** Im Modus „Everything in sidebar“ und eingeklappt gibt es keine obere Leiste über die ganze Breite mehr, nur den schmalen Streifen: oben der Ladybird-Knopf (Dropdown), dann die Tabs und „+“, unten der Lesezeichen-Stern und der Umschalter. Ctrl+L, Alt+D und Neuer Tab öffnen das schwebende Adressfeld direkt in der Mitte.
- **Dateien:** `UI/Qt/TabBar.{cpp,h}` (`hides_toolbar_with_collapsed_sidebar()`, `update_all_tabs_button_for_rail()`, keine Trennlinie der Leiste über der Seite (`update_vertical_tabs_content_separator`), Streifen beginnt oben, Ladybird-Knopf zentriert über dem ganzen Streifen, Stern bekommt seine Größe zurück), `UI/Qt/WindowToolbar.{cpp,h}` (`float_field_for_editing()`), `UI/Qt/Tab.cpp` (`focus_location_editor`).
- **Grenzen:** Der Alle-Tabs-Knopf fehlt im Streifen (kein Platz). Ohne Leiste gleitet das Adressfeld nicht zurück, es verschwindet. Ist das Fenster beim Ctrl+L nicht aktiv, bleibt das Feld bis zum nächsten Bearbeitungsende in der Mitte.

### YouTube-Werbung überspringen
- **Commits:** `a69bb24b`, `d35f5205`, `5dc23b50`, `6ec8619e`, `267fafcc`, `28651fc0`, `28a1a43f`, `407923ba`
- **Braucht:** Userscripts (mit echtem Klick).
- **Was:** Userscript `Meta/personal/UserScripts/youtube-adskip.user.js`: Die Werbedaten bleiben drin (`28651fc0` hat das Löschen aus `267fafcc` wieder entfernt: YouTube merkte es, ließ das Video künstlich lange laden und spielte es nicht mehr automatisch ab). Stattdessen prüft das Script alle 250 ms, ob im Player Werbung läuft (`.ad-showing`), springt dann auf 0,1 s vor das Ende der Werbung, lässt den Rest abspielen (ein Sprung direkt ans Ende blieb pausiert im letzten Bild hängen) und drückt „Überspringen“ (`.ytp-skip-ad-button`, auch auf dem Abschluss-Screen nach der Werbung) per echtem Klick. Bleibt eine Werbung ohne Knopf am Ende stehen, drückt es höchstens alle 2 s „Abspielen“. Das Popup „Werbeblocker sind auf YouTube nicht erlaubt“ (`ytd-enforcement-message-view-model`, X erst nach einer Weile klickbar) und die „YouTube Premium“-Werbung (`yt-upsell-dialog-renderer`, `ytd-mealbar-promo-renderer`) werden samt Abdunkelung entfernt und das Video läuft weiter.
- **Installieren:** Datei nach `~/.config/Ladybird/Profiles/developer/UserScripts/` kopieren (kein Symlink, der Loader nimmt nur normale Dateien), Browser neu starten. Nach Änderungen erneut kopieren.
- **Grenzen:** Hängt an YouTubes CSS-Klassen; ändern die sich, Selektoren anpassen. Banner und Overlay-Werbung bleiben.

### Lesezeichen in Menüs per Mittelklick im neuen Tab
- **Commits:** `6244f499`
- **Was:** Mittelklick auf ein Lesezeichen im Lesezeichen-Menü (Stern im Seitenleisten-Streifen, Ladybird-Menü → Bookmarks, Unterordner) öffnet es in einem neuen Tab, mit Shift im Hintergrund, wie schon in der Lesezeichenleiste. Vorher wählte QMenu den Eintrag beim Loslassen jeder Taste und öffnete ihn im aktuellen Tab.
- **Dateien:** `UI/Qt/Menu.cpp` (`BookmarkMiddleClickFilter`, in `create_application_menu` an jedes Menü gehängt).
- **Grenzen:** Ordner der Lesezeichenleiste behandeln ihre Klicks weiter selbst (deren Filter läuft zuerst).

### Schmale, blasse Scrollbar
- **Commits:** `642f924b`
- **Was:** Die Scrollbar der Seiten ist 3 px breit (vorher 7), beim Drüberfahren 6 px (vorher 11). Der Bereich zum Greifen bleibt 15 px breit. Der Balken ist blasser: Deckkraft 80 statt 128 von 255.
- **Dateien:** `Libraries/LibWeb/Painting/ChromeMetrics.h` (`ZOOM_INVARIANT_SCROLL_THUMB_THICKNESS_THIN`, `ZOOM_INVARIANT_SCROLL_THUMB_THICKNESS`), `Libraries/LibWeb/Rust/src/painting/chrome_geometry.rs` (`scrollbar_colors_for_paint`).
- **Grenzen:** Seiten mit eigener Scrollbar-Farbe (`scrollbar-color`) behalten ihre Farbe. Layout-Tests von upstream, die die alte Breite erwarten, können lokal fehlschlagen.

### Angepinnte Tabs laden erst beim Anklicken
- **Commits:** `e180a4e2`
- **Was:** Beim Wiederherstellen der Sitzung (Browserstart) laden angepinnte Tabs nicht mehr sofort, sondern wie alle anderen erst, wenn man sie auswählt. Bis dahin zeigen sie Titel und Icon aus dem Verlauf und haben keinen WebContent-Prozess. Nur der zuletzt aktive Tab lädt sofort.
- **Dateien:** `UI/Qt/BrowserWindow.cpp` (`restore_tabs`).
- **Grenzen:** Musik/Benachrichtigungen in angepinnten Tabs laufen erst, wenn man sie einmal angeklickt hat.

### Größere senkrechte Tabs
- **Commits:** `9550eb9a`
- **Was:** Tabs in der Seitenleiste sind 40 px hoch (vorher 31), Ecken mit 10 px Radius (vorher 6), Inhalt 12 px vom Rand (vorher 10). Ausgeklappt sind die Titel 1 pt größer (volle Schriftgröße der App statt 1 pt kleiner). Gilt auch für angepinnte Tabs und „+“.
- **Dateien:** `UI/Qt/TabBar.cpp` (`VERTICAL_TAB_HEIGHT`, `VERTICAL_TAB_RADIUS`, `VERTICAL_TAB_CONTENT_LEADING_INSET`, `title_font` in `paintEvent`).
- **Einstellbar:** die drei Konstanten oben in `TabBar.cpp`.

## Lokale Build-Fixes

### Rust-Deprecations nicht als Fehler
- **Commits:** `ea46c981`
- **Was:** `-Adeprecated` in `Meta/CMake/rust_crate.cmake`, weil das System-Rust (1.99) neuer ist als das in `rust-toolchain.toml` festgelegte (1.98).
- **Entfernen,** sobald die Versionen wieder passen.
### CameraServer mit GCC bauen
- **Commits:** `11f434ae`
- **Was:** Die zwei nur clang bekannten Pragmas oben in `Services/CameraServer/PipeWireCameraBackend.cpp` stehen in `#ifdef __clang__`, sonst bricht GCC mit `-Werror=pragmas` ab.
- **Entfernen,** sobald upstream das selbst behoben hat.
