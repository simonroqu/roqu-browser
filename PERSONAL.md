# Eigene Änderungen (Branch `personal`)

Jedes Feature ist ein eigener Commit. Wird ein Feature später erweitert, kommen die weiteren Commit-IDs zum selben Eintrag dazu.
Änderungen an dieser Liste sind eigene Commits und stehen nicht in der Liste.

## Stand
- **Basis (upstream master):** `9c45187b` vom 2026-12-03
- **Zuletzt geprüftes Release:** `2026.48.2`

## Eigenes Repo
- **GitHub:** https://github.com/simonroqu/roqu-browser (öffentlich), Branch `personal` → dort `main`.
- **Remotes:** `origin` = eigenes Repo, `upstream` = LadybirdBrowser/ladybird (volle Historie, nicht mehr shallow).
- **Neueste upstream-Änderungen holen:** `git fetch upstream master && git rebase upstream/master`, dann `git push --force-with-lease origin personal:main` (der Rebase schreibt die Historie um).
- **Commit-Adresse:** In diesem Repo committet git mit der GitHub-noreply-Adresse, damit die private E-Mail nicht öffentlich wird.

## Features

### Userscripts (document-start)
- **Commits:** `6bf2ba2a`, `ed1e4dcc`, `73008c70`
- **Was:** Lädt `*.user.js` aus `~/.config/Ladybird/Profiles/<Profil>/UserScripts/` (eigener Build: Profil `developer`) und führt jedes Script, dessen `@match`/`@include` zur URL passt, im Realm der Seite aus, bevor die Scripts der Seite starten (wie Tampermonkey mit `@run-at document-start`, `@grant none`).
- **Echter Klick:** Während die Userscripts starten, gibt es `window.ladybirdTrustedClick(element)`: klickt die Mitte des Elements über die normale Eingabe der Seite, die Ereignisse sind also `isTrusted` (YouTube ignoriert andere Klicks). Danach wird es wieder gelöscht; Scripts müssen es in einer Funktion festhalten (ein `const` auf oberster Ebene wäre global und für die Seite sichtbar). Nur im obersten Dokument, nicht in iframes.
- **Wofür:** Twitch-Adblock mit `vaft.user.js` aus `pixeltris/TwitchAdSolutions`.
- **Dateien:** `Libraries/LibWeb/Page/UserScripts.{h,cpp}` (neu), `Libraries/LibWeb/DOM/Document.cpp` (Hook), `Services/WebContent/WebContentServer.ipc` + `ConnectionFromClient.{h,cpp}` (IPC `set_user_scripts`), `Libraries/LibWebView/Application.cpp` (Dateien lesen), `Tests/LibWeb/TestUserScripts.cpp` (Test).
- **Grenzen:** Neue oder geänderte Scripts erst nach Browser-Neustart aktiv. `@match` ist ein einfaches Glob über die ganze URL. Keine `GM_*`-APIs, keine isolierte Welt.
- **Test:** `Build/release/bin/TestLibWeb match_patterns`

### Schwebendes Adressfeld (wie Zen)
- **Commits:** `88b2b24e`, `13e90901`, `c6ee2253`, `76f1f924`, `f4a46094`, `47543c30`
- **Was:** Sobald man in die Adressleiste klickt (oder Ctrl+L), erscheint das Feld direkt in der Mitte des Fensters (720 px breit, ¼ der Fensterhöhe von oben): es blendet ein und steigt dabei 8 px an seinen Platz (180 ms), Vorschläge direkt darunter. Man kann sofort tippen. Der Rest des Fensters wird weich abgedunkelt, die aktuelle Seite bleibt im Hintergrund sichtbar. Escape, Enter oder Klick daneben: Feld ist sofort wieder an seinem Platz, nur die Abdunkelung blendet aus. Unter Windows blendet das Feld nicht ein (natives Fenster würde aus Schwarz einblenden), es steigt nur. Wechselt man in ein anderes Fenster, bleibt das Feld samt Eingabe stehen und man macht beim Zurückkommen dort weiter. Aussehen wie Zen: 14 px Innenabstand, Ecken mit 12 px Radius, Vorschläge 44 px hoch als „Titel — Adresse“, kein blauer Fokusrand.
- **Dateien:** `UI/Qt/WindowToolbar.{cpp,h}` (`FieldBackdrop`, `move_field_panel`, `update_field_panel`), `UI/Qt/LocationEdit.{cpp,h}` (`focusOutEvent`: Fensterwechsel parkt die Bearbeitung), `UI/Qt/Autocomplete.cpp` (Zeilen).
- **Einstellbar:** `FLOATING_FIELD_WIDTH`, `FLOATING_FIELD_TOP_FRACTION`, `FLOATING_FIELD_BACKDROP_ALPHA`, `FLOATING_FIELD_ANIMATION_DURATION_MS`, `FLOATING_FIELD_RISE`, `FLOATING_FIELD_PADDING`, `FLOATING_FIELD_CORNER_RADIUS` oben in `WindowToolbar.cpp`; `ROW_HEIGHT` usw. oben in `Autocomplete.cpp`.
- **Hintergrund:** Unter Linux liegt die Seite in einem eigenen Vulkan-Fenster über der UI. Solange die Abdunkelung sichtbar ist, zeichnet Qt die Seite selbst (`add_floating_surface`), sonst wäre das Feld unsichtbar. Beim Umschalten malt Qt die Seite sofort (`hide_page_surface` in `UI/Qt/WebContentViewLinux.cpp`), sonst blitzte sie beim Klick auf „+“ manchmal ein Bild lang weiß auf.
- **Grenzen:** Während das Feld offen ist, kann ein Video im Hintergrund etwas ruckeln.

### Meistbesuchte Seiten im Adressfeld
- **Commits:** `65fea3ef`, `1f11785b`
- **Braucht:** Schwebendes Adressfeld (ohne geht es auch, aber dann klappt die Liste unter der Leiste auf).
- **Was:** Sobald man ins Adressfeld klickt (oder Ctrl+L, Neuer Tab), stehen darunter die 5 Seiten mit der besten Frecency (häufig + kürzlich besucht, dieselbe Bewertung wie bei getippten Vorschlägen) aus den letzten 200 besuchten. Dasselbe, wenn man das Feld leert. Sobald man tippt, kommen die normalen Vorschläge. Keiner davon wird automatisch ausgewählt, Enter ohne Auswahl geht also zur Adresse im Feld. Weil immer Vorschläge offen sind, schließt ein einziges Escape alles (vorher zweimal).
- **Dateien:** `Libraries/LibWebView/AutocompleteRanker.{h,cpp}` (`rank_top_sites`), `Libraries/LibWebView/AutocompleteService.cpp` (leere Eingabe → Top-Seiten), `Libraries/LibWebView/Autocomplete.cpp` (leere Eingabe: nur Top-Seiten, max. 5), `Libraries/LibWebView/Omnibox.{h,cpp}` (`show_top_sites`), `Libraries/LibWebView/HistoryStore.cpp` (`list_entries` abbrechbar, sonst Absturz, wenn eine neue Abfrage die laufende abbricht), `UI/Qt/LocationEdit.cpp` (beim Fokussieren abfragen, Escape), `Tests/LibWebView/TestAutocompleteRanker.cpp` (Test).
- **Grenzen:** Nur die letzten 200 besuchten Seiten zählen; eine alte Lieblingsseite, die lange nicht besucht wurde, fehlt. Einzelne Unterseiten (z. B. ein Video) können auftauchen, Seiten werden nicht zu Domains zusammengefasst.
- **Test:** `cd Tests/LibWebView && ../../Build/release/bin/TestLibWebView top_sites`

### Neuer Tab erst bei Enter
- **Commits:** `32b2bf47`, `45da5a95`
- **Braucht:** Schwebendes Adressfeld.
- **Was:** Ctrl+T / „+“ öffnet keinen Tab sofort, sondern das leere schwebende Feld über der aktuellen Seite. Enter öffnet den neuen Tab direkt mit der Eingabe (ohne Neuer-Tab-Seite davor, die auch nicht mehr im Verlauf landet). Er lädt im Hintergrund, und das Fenster wechselt erst zu ihm, wenn er die Seite gezeichnet hat (spätestens nach 300 ms, wie Firefox/Zen beim Tab-Wechsel), so blitzt nichts Leeres auf. Escape oder Klick daneben öffnet keinen.
- **Dateien:** `UI/Qt/Tab.{cpp,h}` (`start_new_tab_entry`, `end_new_tab_entry`, `activate_once_painted`), `UI/Qt/WebContentView.{cpp,h}` (`on_next_paint`), `UI/Qt/BrowserWindow.cpp` (`open_new_tab`).
- **Grenzen:** Ist im Fenster noch keine Seite geladen, öffnet „Neuer Tab“ wie bisher sofort.
- **Einstellbar:** `NEW_TAB_PAINT_TIMEOUT_MS` in `Tab.cpp`.

### Seitenleiste „Everything in sidebar“ auch rechts
- **Commits:** `02276c85`
- **Was:** Die Einstellung „Sidebar position“ gilt auch im Modus „Everything in sidebar“ (vorher immer links). Die Leiste sitzt dann rechts, innen bleibt der Aufbau wie links (oben Ladybird-Knopf + Zurück/Vor/Neu laden, unten Umschalter in der Ecke).
- **Dateien:** `UI/Qt/BrowserWindow.cpp` (Position nicht mehr erzwungen), `UI/Qt/TabBar.{cpp,h}` (`has_right_sidebar_layout()`: innerer Aufbau vs. Geometrie), `Base/res/ladybird/about-pages/settings/tabs.js` (Auswahl sichtbar), `Libraries/LibWebView/Settings.h` (Kommentar).
- **Grenzen:** Auf der rechten Seite gleitet die Leiste beim Auf-/Zuklappen nicht, sie springt.

### Eingeklappte Seitenleiste ohne obere Leiste
- **Commits:** `9d37b436`, `5607bb15`
- **Braucht:** Schwebendes Adressfeld (für Ctrl+L / Neuer Tab ohne Leiste).
- **Was:** Im Modus „Everything in sidebar“ und eingeklappt gibt es keine obere Leiste über die ganze Breite mehr, nur den schmalen Streifen: oben der Ladybird-Knopf (Dropdown), dann die Tabs und „+“, unten der Lesezeichen-Stern und der Umschalter. Ctrl+L, Alt+D und Neuer Tab öffnen das schwebende Adressfeld direkt in der Mitte.
- **Dateien:** `UI/Qt/TabBar.{cpp,h}` (`hides_toolbar_with_collapsed_sidebar()`, `update_all_tabs_button_for_rail()`, keine Trennlinie der Leiste über der Seite (`update_vertical_tabs_content_separator`), Streifen beginnt oben, Ladybird-Knopf zentriert über dem ganzen Streifen, Stern bekommt seine Größe zurück), `UI/Qt/WindowToolbar.{cpp,h}` (`float_field_for_editing()`), `UI/Qt/Tab.cpp` (`focus_location_editor`).
- **Grenzen:** Der Alle-Tabs-Knopf fehlt im Streifen (kein Platz). Ohne Leiste gleitet das Adressfeld nicht zurück, es verschwindet. Ist das Fenster beim Ctrl+L nicht aktiv, bleibt das Feld bis zum nächsten Bearbeitungsende in der Mitte.

### YouTube-Werbung überspringen
- **Commits:** `f4182c22`, `c4ba380c`, `bc0a6ebc`, `0894d8b4`, `d08455b7`, `d75f9f5a`, `265178cf`, `5d08f3c4`, `4bae49de`, `698274e9`, `2c886178`, `df1c941a`, `8f0f739e`, `517f924e`, `0ac08672`
- **Braucht:** Userscripts (mit echtem Klick).
- **Was:** Userscript `Meta/personal/UserScripts/youtube-adskip.user.js` mit den aktuellen YouTube-Regeln von uBlock Origin (uAssets `quick-fixes.txt`/`filters.txt`, Stand 2026-12-03), übertragen als Code, weil Ladybird keine uBO-Scriptlets kann:
  - Werbung raus: Startdaten (`ytInitialPlayerResponse.adPlacements` usw. → `undefined`), per `fetch` geladene Player-Daten (`"adPlacements"`/`"adSlots"` → `"no_ads"`); Frames bekommen das veränderte `fetch`.
  - Sperrt YouTube trotzdem (`UNPLAYABLE`, Werbeblocker-Hinweis) oder hängt der Player: Video **im Player** neu laden (`loadVideoById`), mit einem Kennzeichen im User-Agent (`oaeb`, `eafg`, beim Hängen `channel`), nach dem die Anfrage an YouTubes Player-API beim Serialisieren angepasst wird (`clientScreen: CHANNEL` bzw. `params`, Referer `#reloadxhr`). Klappt es nicht, nächstes Kennzeichen. YouTubes `onAbnormalityDetected`-Rückrufe laufen nicht, die 17-s-Wartezeit der Sperre dauert 17 ms, Werbung im Videostrom (SSAP) wird übersprungen. Premium-Accounts bleiben unberührt.
  - Eigene Abweichungen: nach dem letzten Kennzeichen ist Schluss (uBO lädt dann bei jeder Seitenänderung neu, das wären endlos Anfragen), und jedes Video bekommt eigene Versuche.
  - Rest von uns: Werbung, die trotzdem kommt, wird nur per echtem Klick auf „Überspringen“ übersprungen (YouTube sperrt, wenn das Werbevideo vorgespult, beschleunigt oder stummgeschaltet wird); „Abspielen“ bei hängender Werbung; Premium-/Sperr-Popups werden entfernt.
- **Lizenz:** uAssets ist GPL-3.0, deshalb stehen Script und Test unter GPL-3.0-or-later (SPDX-Kopf in der Datei); der Rest des Repos bleibt BSD-2.
- **Was nicht geht (Stand 2026-12-03):** Das Werbevideo anfassen (Vorspulen `265178cf`, 16-fach `8f0f739e`, Stummschalten `698274e9`) sperrt sofort. Die Seite nach einer Sperre neu laden (`4bae49de`) half nicht, weil die Anfrage dieselbe blieb; ausgebaut, uBOs Neuladen im Player ersetzt es.
- **Aktualisieren:** Wenn YouTube wieder sperrt, die YouTube-Zeilen in uAssets (`filters/quick-fixes.txt`, Abschnitte zu Issue 30157/27415/20586) mit dem Stand im Script vergleichen und Änderungen übertragen.
- **Installieren:** Datei nach `~/.config/Ladybird/Profiles/developer/UserScripts/` kopieren (kein Symlink, der Loader nimmt nur normale Dateien), Browser neu starten. Nach Änderungen erneut kopieren.
- **Grenzen:** Hängt an YouTubes internen Namen und an uBOs Stand vom 2026-12-03; YouTube ändert das laufend. XHR-Antworten und Shorts-Werbung (uBO hat Regeln dafür) sind nicht übertragen. Banner und Overlay-Werbung bleiben.
- **Test:** `node Meta/personal/UserScripts/youtube-adskip.test.js Meta/personal/UserScripts/youtube-adskip.user.js` (offline, nachgebaute Seite: Anfragen-Änderung, Startdaten, `fetch`, 17-s-Wartezeit, Neuladen im Player mit Grenze, Premium, Werbevideo unberührt).
- **Debug:** Installiert ist eine Fassung mit Protokoll: Alt+Shift+D im YouTube-Tab kopiert Player-Zustand und die letzten Aktionen in die Zwischenablage. Nicht im Repo.

### Lesezeichen in Menüs per Mittelklick im neuen Tab
- **Commits:** `d4cbab3b`
- **Was:** Mittelklick auf ein Lesezeichen im Lesezeichen-Menü (Stern im Seitenleisten-Streifen, Ladybird-Menü → Bookmarks, Unterordner) öffnet es in einem neuen Tab, mit Shift im Hintergrund, wie schon in der Lesezeichenleiste. Vorher wählte QMenu den Eintrag beim Loslassen jeder Taste und öffnete ihn im aktuellen Tab.
- **Dateien:** `UI/Qt/Menu.cpp` (`BookmarkMiddleClickFilter`, in `create_application_menu` an jedes Menü gehängt).
- **Grenzen:** Ordner der Lesezeichenleiste behandeln ihre Klicks weiter selbst (deren Filter läuft zuerst).

### Schmale, blasse Scrollbar
- **Commits:** `535f034e`
- **Was:** Die Scrollbar der Seiten ist 3 px breit (vorher 7), beim Drüberfahren 6 px (vorher 11). Der Bereich zum Greifen bleibt 15 px breit. Der Balken ist blasser: Deckkraft 80 statt 128 von 255.
- **Dateien:** `Libraries/LibWeb/Painting/ChromeMetrics.h` (`ZOOM_INVARIANT_SCROLL_THUMB_THICKNESS_THIN`, `ZOOM_INVARIANT_SCROLL_THUMB_THICKNESS`), `Libraries/LibWeb/Rust/src/painting/chrome_geometry.rs` (`scrollbar_colors_for_paint`).
- **Grenzen:** Seiten mit eigener Scrollbar-Farbe (`scrollbar-color`) behalten ihre Farbe. Layout-Tests von upstream, die die alte Breite erwarten, können lokal fehlschlagen.

### Angepinnte Tabs laden erst beim Anklicken
- **Commits:** `13dc6b4c`
- **Was:** Beim Wiederherstellen der Sitzung (Browserstart) laden angepinnte Tabs nicht mehr sofort, sondern wie alle anderen erst, wenn man sie auswählt. Bis dahin zeigen sie Titel und Icon aus dem Verlauf und haben keinen WebContent-Prozess. Nur der zuletzt aktive Tab lädt sofort.
- **Dateien:** `UI/Qt/BrowserWindow.cpp` (`restore_tabs`).
- **Grenzen:** Musik/Benachrichtigungen in angepinnten Tabs laufen erst, wenn man sie einmal angeklickt hat.

### Größere senkrechte Tabs
- **Commits:** `057ce2db`
- **Was:** Tabs in der Seitenleiste sind 40 px hoch (vorher 31), Ecken mit 10 px Radius (vorher 6), Inhalt 12 px vom Rand (vorher 10). Ausgeklappt sind die Titel 1 pt größer (volle Schriftgröße der App statt 1 pt kleiner). Gilt auch für angepinnte Tabs und „+“.
- **Dateien:** `UI/Qt/TabBar.cpp` (`VERTICAL_TAB_HEIGHT`, `VERTICAL_TAB_RADIUS`, `VERTICAL_TAB_CONTENT_LEADING_INSET`, `title_font` in `paintEvent`).
- **Einstellbar:** die drei Konstanten oben in `TabBar.cpp`.

### Passwortmanager (Import + automatisch ausfüllen)
- **Commits:** `8502cac0`, `5bcdd407`
- **Was:** Ladybird-Menü → „Import Passwords…“ öffnet ein Popover im Stil des Browsers (abgerundete Karte am Ladybird-Knopf, Browser als Kacheln, keine Icons). Man wählt den Browser, aus dem importiert wird (Zen, Firefox, LibreWolf, Chrome, Chromium, Brave, Vivaldi, Edge, Safari, Bitwarden oder eine andere CSV mit `url`, `username`, `password`). Ladybird erklärt, wie man dort die Passwörter als CSV exportiert, liest die Datei ein und bietet danach an, die Klartext-CSV zu löschen. Gleiche Seite + gleicher Benutzername ersetzt den alten Eintrag.
- **Speicher:** Ein Eintrag im System-Schlüsselbund (Secret Service, hier GNOME Keyring, verschlüsselt), angelegt mit `secret-tool` (Paket `libsecret`), Attribute `application=org.ladybird.Ladybird type=saved-logins`. Ansehen/Löschen: `secret-tool lookup …` / `secret-tool clear …` bzw. Seahorse. Im Browser liegen die Logins nur im Speicher.
- **Ausfüllen:** Nach jedem Seitenladen bekommt die Seite nur den Login ihrer exakten Origin (ein für `http://` gespeicherter auch auf `https://` desselben Hosts, nie umgekehrt, keine Subdomains). Gefüllt werden leere Passwortfelder, das Textfeld davor mit dem Benutzernamen und Felder mit `autocomplete="username"` (zweistufige Logins); Formulare, die bis 60 s nach dem Laden erscheinen, auch. Das Skript prüft die Origin in der Seite noch einmal. Seiten, die vor dem Schlüsselbund fertig sind, werden nachgeholt.
- **Dateien:** `Libraries/LibWebView/SavedLogins.{h,cpp}` (neu: CSV lesen, JSON, Ausfüllskript), `UI/Qt/PasswordStore.{h,cpp}` (neu: Schlüsselbund, Import-Popover `PasswordImportPopover`), `UI/Qt/ChromeStyle.cpp` (`password_import_popover_style_sheet`), `UI/Qt/Tab.cpp` (`on_load_finish`), `UI/Qt/BrowserWindow.cpp` (Menüpunkt), `UI/Qt/Application.cpp` (Laden beim Start), `Services/Hub/HubServer.ipc` + `ConnectionFromUI.{h,cpp}` (IPC `view_run_javascript`), `Tests/LibWebView/TestSavedLogins.cpp` (Test).
- **Grenzen:** Neue oder geänderte Passwörter werden nicht gespeichert (nur Import). Bei mehreren Konten für eine Seite wird das zuletzt benutzte gefüllt, keine Auswahl. Keine Logins in iframes, keine HTTP-Auth-Dialoge. Keine Passwortliste in der Oberfläche.
- **Test:** `cd Tests/LibWebView && for t in firefox_csv other_browsers_csv round_trip_and_merge fill_script; do ../../Build/release/bin/TestLibWebView $t; done`

### Roqu Browser (Name + Logo)
- **Commits:** `18f929d9`, `a342c69c`, `0b30e6e4`, `a63a390a`, `385af4f0`, `b413120d`, `ec061a85`, `faad4b04`, `f6b1aaf3`
- **Was:** Der Browser heißt überall, wo man es liest, „Roqu Browser“: Fenstertitel, Menüs, Dialoge, Popover, interne Seiten (Willkommen, About, Einstellungen …), Benachrichtigungen, Mediensteuerung, Starter. Das Logo, ein Pixel-Art-Kopf einer altgriechischen Marmorstatue (`~/Pictures/ancient-greek-marble-statue-head.aseprite`, 32×32) auf einer abgerundeten rosa Kachel (`#f5b8cf`), ersetzt die Ladybird-Schleife (vorher: Frosch `cute-frog-head.aseprite`) im Menüknopf, als Fenster-/App-Icon, als Favicon der internen Seiten und auf Willkommens- und About-Seite. Die About-Seite sagt „built on Ladybird“.
- **Bleibt „Ladybird“:** User-Agent und Client Hints (Webkompatibilität), App-ID `org.ladybird.Ladybird`, Profil- und Datenpfade (`~/.config/Ladybird/…`, bestehende Profile laufen weiter), Absturz- und Webcompat-Berichte (gehen ans Ladybird-Projekt), Copyright- und Lizenzhinweise, Code-Bezeichner, Ladybirds eigene Dateien und Ordner (`Base/res/ladybird/`, `LadybirdButton`, `ladybird.qrc`, `Meta/ladybird.py` …), damit upstream-Änderungen sauber durchgehen. Umbenannt sind nur Dateien, die es nur bei Roqu gibt oder deren Inhalt ganz Roqu ist (Logo-Bilder, README).
- **Dateien:** `README.md` (Roqu Browser mit Logo, „basiert auf Ladybird“, Liste der Features), `UI/Icons/roqu-browser{,-private}.png` (256 px, Nearest-Neighbor), `Base/res/icons/48x48/app-browser.png`, `Meta/CMake/freedesktop/org.ladybird.Ladybird.{svg,desktop}`, `Base/res/ladybird/about-pages/{welcome,version}.html` + `welcome.css` (Logo als Inline-SVG, ein Rechteck pro Pixel-Lauf), `UI/Qt/LadybirdButton.{h,cpp}` (Logo statt `paint_logomark`; der Menüknopf ist nur das Logo auf der rosa Kachel, 26 px, der Kopf füllt die Kachel fast ganz aus (wie bei allen Icons: `LOGO_IN_TILE` in `Meta/roqu_icons.py`), ohne Rahmen und Pfeil, mit Hand-Mauszeiger; solange das Menü offen ist, schaut der Kopf überrascht mit großen Comedy-Augen und offenem Mund: geschlossen = `UI/Icons/roqu-browser.png`, offen = `UI/Icons/roqu-browser-surprised.png` = 2. Frame der .aseprite-Datei), `Libraries/LibCore/CMakeLists.txt` (`browser_product_name`), Texte in `UI/Qt/*.cpp`, `Base/res/ladybird/about-pages/**`, `Libraries/LibWebView/{MediaSessionCoordinator,NotificationFreedesktopArguments}.cpp`.
- **macOS:** App-Icon = Logo auf der rosa Kachel nach Apples Raster (Iconset), Farbe der Kachel für macOS 26 in `icon.json`, dazu die Ebenen für macOS 26 (`UI/Icons/macos/AppIcon.icon/Assets/mark*.svg`, Kachel kommt dort aus `icon.json`). `UI/Info.plist`: Name, Menüname und Berechtigungstexte „Roqu Browser“. Installiertes Bundle heißt „Roqu Browser.app“ (`UI/cmake/InstallRules.cmake`, `ladybird_bundle`; alle Pfade daraus in Anführungszeichen wegen des Leerzeichens), im Build-Ordner bleibt `Ladybird.app` (Entwickler-Skripte). Downloads: Gatekeeper sagt „Roqu Browser“; Passkeys im Schlüsselbund heißen „Roqu Browser passkey for …“.
- **Windows:** .exe-Icon = Logo auf der rosa Kachel aus `UI/Icons/windows/icon_{16…256}.png` (`UI/CMakeLists.txt`). `UI/ladybird.rc.in`: Programmname/Beschreibung „Roqu Browser“ (Taskleiste). Installer (`Meta/CMake/cpack_project_config.cmake`): Name, Ordner, Startmenü „Roqu Browser“, eigene AppId `org.roqu.RoquBrowser` (überschreibt nie ein echtes Ladybird).
- **Logo ändern:** `python3 Meta/roqu_icons.py ~/Pictures/ancient-greek-marble-statue-head.aseprite --background '#f5b8cf'` (`--background` = Farbe der Kachel, ohne steht das Logo frei) erzeugt alle Icons für Linux, macOS, Windows und das Logo auf Willkommens-/About-Seite neu (braucht `python-pillow` und `aseprite`). Lokal danach `Meta/CMake/freedesktop/org.ladybird.Ladybird.svg` nach `~/.local/share/icons/hicolor/scalable/apps/` kopieren.
- **Grenzen:** Nach jedem Rebase können neue upstream-Texte wieder „Ladybird“ sagen; neue Stellen mitziehen. macOS- und Windows-Teil sind nur unter Linux geprüft (Build, Test-Installation, Info.plist gültig, ICO mit allen 7 Größen); auf einem Mac/Windows-Rechner noch nicht gebaut.

### „+“ mittig in der ausgeklappten Seitenleiste
- **Commits:** `c87fb082`
- **Was:** Der Neuer-Tab-Knopf („+“) unter den senkrechten Tabs zeigt sein Plus in der Mitte der Zeile statt links an der Stelle, wo bei Tabs das Icon sitzt. Eingeklappt war es schon mittig.
- **Dateien:** `UI/Qt/TabBar.cpp` (`NewTabButton::paintEvent`, `icon_rect`).

## Lokale Build-Fixes

### Rust-Deprecations nicht als Fehler
- **Commits:** `5176408c`
- **Was:** `-Adeprecated` in `Meta/CMake/rust_crate.cmake`, weil das System-Rust (1.99) neuer ist als das in `rust-toolchain.toml` festgelegte (1.98).
- **Entfernen,** sobald die Versionen wieder passen.
