# Personal changes (branch `personal`)

Each feature is its own commit. When a feature is extended later, the new commit IDs are added to the same entry.
Changes to this list are their own commits and are not listed here.

## Status
- **Base (upstream master):** `c2e081b2` from 2026-12-05 (from now on: release tags only)
- **Last checked release:** `2026.49.1`

## Own repo
- **GitHub:** https://github.com/simonroqu/roqu-browser (public, not a GitHub fork, but with Ladybird's full history), branch `personal` → `main` there.
- **Remotes:** `origin` = own repo, `upstream` = LadybirdBrowser/ladybird (full history, no longer shallow).
- **Pulling in the newest upstream changes:** only when there is a new release, onto its tag: `git fetch upstream --tags && git rebase <newest release tag>` (newest: `gh release list --repo LadybirdBrowser/ladybird --limit 1`), then `git push --force-with-lease origin personal:main` (the rebase rewrites history). Ladybird tags its releases on weekly `release/<year>.<week>` branches cut from master, so a new tag can be older than the current base: rebase only if `git merge-base --is-ancestor <current base> <tag>` succeeds, otherwise wait for the next release.
- **Commit address:** In this repo, git commits with the GitHub noreply address, so the private email doesn't become public.

## Features

### User scripts (document-start)
- **Commits:** `18a6fd64`, `90e6b986`, `229d388f`, `21f6935a`
- **What:** Loads `*.user.js` from `~/.config/Ladybird/Profiles/<profile>/UserScripts/` (own build: profile `developer`) and runs every script whose `@match`/`@include` matches the URL in the page's realm, before the page's scripts start (like Tampermonkey with `@run-at document-start`, `@grant none`).
- **Real click:** While the user scripts start, there is `window.ladybirdTrustedClick(element)`: it clicks the middle of the element through the page's normal input, so the events are `isTrusted` (YouTube ignores other clicks). Afterwards it is deleted again; scripts have to keep hold of it in a function (a top-level `const` would be global and visible to the page). Only in the top-level document, not in iframes.
- **For:** Twitch ad blocking with `vaft.user.js` from `pixeltris/TwitchAdSolutions`.
- **Files:** `Libraries/LibWeb/Page/UserScripts.{h,cpp}` (new), `Libraries/LibWeb/DOM/Document.cpp` (hook), `Services/WebContent/WebContentServer.ipc` + `ConnectionFromClient.{h,cpp}` (IPC `set_user_scripts`), `Libraries/LibWebView/Application.cpp` (reading the files), `Tests/LibWeb/TestUserScripts.cpp` (test).
- **Limits:** New or changed scripts only take effect after a browser restart. `@match` is a simple glob over the whole URL. No `GM_*` APIs, no isolated world.
- **Test:** `Build/release/bin/TestLibWeb match_patterns`

### Floating address field (like Zen)
- **Commits:** `04118058`, `3d180412`, `fafb7091`, `abe984e8`, `1f26c82c`, `432e1c97`
- **What:** As soon as you click into the address bar (or press Ctrl+L), the field appears right in the middle of the window (720 px wide, ¼ of the window height from the top): it fades in while rising 8 px into place (180 ms), with suggestions right below. You can type right away. The rest of the window is softly dimmed, the current page stays visible in the background. Escape, Enter or a click outside: the field is back in its place at once, only the dimming fades out. On Windows the field doesn't fade in (the native window would fade in from black), it only rises. If you switch to another window, the field stays where it is with its input, and you continue there when you come back. Looks like Zen: 14 px padding, corners with a 12 px radius, suggestions 44 px tall as "Title — Address", no blue focus ring.
- **Files:** `UI/Qt/WindowToolbar.{cpp,h}` (`FieldBackdrop`, `move_field_panel`, `update_field_panel`), `UI/Qt/LocationEdit.{cpp,h}` (`focusOutEvent`: switching windows parks the edit), `UI/Qt/Autocomplete.cpp` (rows).
- **Tunable:** `FLOATING_FIELD_WIDTH`, `FLOATING_FIELD_TOP_FRACTION`, `FLOATING_FIELD_BACKDROP_ALPHA`, `FLOATING_FIELD_ANIMATION_DURATION_MS`, `FLOATING_FIELD_RISE`, `FLOATING_FIELD_PADDING`, `FLOATING_FIELD_CORNER_RADIUS` at the top of `WindowToolbar.cpp`; `ROW_HEIGHT` etc. at the top of `Autocomplete.cpp`.
- **Background:** On Linux, the page sits in its own Vulkan window above the UI. While the dimming is visible, Qt draws the page itself (`add_floating_surface`), otherwise the field would be invisible. When switching, Qt paints the page at once (`hide_page_surface` in `UI/Qt/WebContentViewLinux.cpp`), otherwise it sometimes flashed white for one frame when clicking "+".
- **Limits:** While the field is open, a video in the background can stutter a little.

### Most visited sites in the address field
- **Commits:** `6e162c87`, `c277c6f6`
- **Needs:** Floating address field (works without it too, but then the list drops down below the bar).
- **What:** As soon as you click into the address field (or Ctrl+L, New Tab), the 5 sites with the best frecency (frequently + recently visited, the same scoring as for typed suggestions) out of the last 200 visited are listed below it. The same when you clear the field. As soon as you type, the normal suggestions appear. None of them is selected automatically, so Enter without a selection goes to the address in the field. Since suggestions are always open, a single Escape closes everything (it used to take two).
- **Files:** `Libraries/LibWebView/AutocompleteRanker.{h,cpp}` (`rank_top_sites`), `Libraries/LibWebView/AutocompleteService.cpp` (empty input → top sites), `Libraries/LibWebView/Autocomplete.cpp` (empty input: only top sites, max. 5), `Libraries/LibWebView/Omnibox.{h,cpp}` (`show_top_sites`), `Libraries/LibWebView/HistoryStore.cpp` (`list_entries` cancellable, otherwise a crash when a new query cancels the running one), `UI/Qt/LocationEdit.cpp` (query on focus, Escape), `Tests/LibWebView/TestAutocompleteRanker.cpp` (test).
- **Limits:** Only the last 200 visited sites count; an old favorite that hasn't been visited in a long time is missing. Single subpages (e.g. a video) can show up; pages aren't grouped into domains.
- **Test:** `cd Tests/LibWebView && ../../Build/release/bin/TestLibWebView top_sites`

### New tab only on Enter
- **Commits:** `5e715870`, `aee844e5`
- **Needs:** Floating address field.
- **What:** Ctrl+T / "+" doesn't open a tab right away, but the empty floating field over the current page. Enter opens the new tab directly with the input (without a New Tab page first, which no longer ends up in the history either). It loads in the background, and the window only switches to it once it has painted the page (after 300 ms at the latest, like Firefox/Zen when switching tabs), so nothing blank flashes. Escape or a click outside opens none.
- **Files:** `UI/Qt/Tab.{cpp,h}` (`start_new_tab_entry`, `end_new_tab_entry`, `activate_once_painted`), `UI/Qt/WebContentView.{cpp,h}` (`on_next_paint`), `UI/Qt/BrowserWindow.cpp` (`open_new_tab`).
- **Limits:** If no page is loaded in the window yet, "New Tab" opens right away as before.
- **Tunable:** `NEW_TAB_PAINT_TIMEOUT_MS` in `Tab.cpp`.

### "Everything in sidebar" sidebar on the right too
- **Commits:** `1350eb24`
- **What:** The "Sidebar position" setting also applies in "Everything in sidebar" mode (it used to be always on the left). The sidebar then sits on the right, with the same layout inside as on the left (at the top the Roqu button + Back/Forward/Reload, at the bottom the toggle in the corner).
- **Files:** `UI/Qt/BrowserWindow.cpp` (position no longer forced), `UI/Qt/TabBar.{cpp,h}` (`has_right_sidebar_layout()`: inner layout vs. geometry), `Base/res/ladybird/about-pages/settings/tabs.js` (choice visible), `Libraries/LibWebView/Settings.h` (comment).
- **Limits:** On the right side, the sidebar doesn't slide when expanding/collapsing, it jumps.

### Collapsed sidebar without a top bar
- **Commits:** `859da2fb`, `38219e8c`
- **Needs:** Floating address field (for Ctrl+L / New Tab without the bar).
- **What:** In "Everything in sidebar" mode, when collapsed, there is no full-width top bar anymore, only the narrow strip: at the top the Roqu button (dropdown), then the tabs and "+", at the bottom the bookmark star and the toggle. Ctrl+L, Alt+D and New Tab open the floating address field directly in the middle.
- **Files:** `UI/Qt/TabBar.{cpp,h}` (`hides_toolbar_with_collapsed_sidebar()`, `update_all_tabs_button_for_rail()`, no separator line of the bar above the page (`update_vertical_tabs_content_separator`), the strip starts at the top, the Roqu button is centered over the whole strip, the star gets its size back), `UI/Qt/WindowToolbar.{cpp,h}` (`float_field_for_editing()`), `UI/Qt/Tab.cpp` (`focus_location_editor`).
- **Limits:** The All Tabs button is missing from the strip (no room). Without the bar, the address field doesn't slide back, it disappears. If the window isn't active on Ctrl+L, the field stays in the middle until the next edit ends.

### Skipping YouTube ads (removed)
- **Commits:** `597d1879`, `8dca89ae`, `19f5844c`, `ec80030d`, `7997e39a`, `9967374a`, `9d93d88c`, `ff672432`, `aeeba79d`, `095b9835`, `8656abe9`, `2e766f40`, `35550ae4`, `1a62128c`, `9c50012f`, `6ddd9f03`, `82556035`, `a897a1cc`, `a8365857`, removed in `f5faa12a`
- **What it was:** User script `Meta/personal/UserScripts/youtube-adskip.user.js` (+ `youtube-adskip.test.js`, GPL-3.0-or-later) with uBlock Origin's YouTube rules from uAssets ported as code: reload in the player with user agent markers when YouTube blocks, real click on "Skip", Premium/block popups removed.
- **Why removed:** Since "uBlock Origin scriptlets and lists" (with uBlock filters + Quick fixes on), uBO alone keeps YouTube free of ads, fast and unblocked (user's check 2026-12-07, with the script and Response rewrites off). uBO's lists update themselves, the port didn't.
- **Getting it back:** `git show f5faa12a^:Meta/personal/UserScripts/youtube-adskip.user.js > ~/.config/Ladybird/Profiles/developer/UserScripts/youtube-adskip.user.js` (the test: same with `youtube-adskip.test.js`), restart the browser, then compare it with uAssets' current YouTube lines.
- **Still there:** `youtube-debug.user.js` in the profile only (not in the repo): logs every second whether an ad plays or YouTube blocks; Alt+Shift+D copies the log and the player state.

### Response rewrites
- **Commits:** `65ebe4b6`
- **What:** The network process replaces strings in the bodies of responses whose URL starts with a given prefix, before the page sees them (like uBlock Origin's `replace=` filters in Firefox). Rules in the profile's `ResponseRewrites.txt`, one per line: `<URL prefix> <from> <to>`, `#` comments. `from` and `to` must be just as long, so the body keeps its Content-Length. A match cut by a chunk boundary is caught (the end of each chunk is held back). Responses with rules are neither read from nor stored in the disk cache, so switching off or editing applies at once.
- **For:** YouTube: `Meta/personal/ResponseRewrites.txt` renames `"adPlacements"`, `"playerAds"`, `"adSlots"` in the watch page, `/youtubei/v1/player`, `/get_watch` and playlists.
- **Installing:** Copy `Meta/personal/ResponseRewrites.txt` to `~/.config/Ladybird/Profiles/developer/`. Edits take effect for new network processes (restart) or when the switch is turned off and on.
- **Files:** Since upstream rewrote the network process in Rust (2026-12-05, now `libexec/ladybird-net`), in Rust: `Services/RequestServer/Rust/src/response_rewrites.rs` (new: parsing, rewriter, unit tests), `.../request.rs` (`on_data_received`, `handle_fetch_complete`, cache bypass in `handle_initial_state`, rewriter per try in `handle_fetch_state`), `.../server.rs` (rules in `Server::response_rewrites`, message `SetResponseRewrites`), `.../lib.rs`; `RequestServerControl.ipc` (IPC `set_response_rewrites`), `Libraries/LibWebView/HelperProcess.cpp` (sends the file).
- **Limits:** Only same-length plain strings, no regex. Only fetches (also XHR and documents), not WebSockets.
- **Test:** `$(find Build/release/cargo -path '*deps/requestserver_service-*' -type f -executable | head -1) response_rewrites` (Rust unit tests: parsing, a match cut at every byte).

### Switches for Roqu's blocking
- **Commits:** `fc03a45d`
- **Needs:** User scripts, Response rewrites.
- **What:** Settings → Content blocking has a "Roqu Browser" section: one switch for "Rewrite responses" and one for each user script in the profile (named by its `@name`, e.g. TwitchAdSolutions (vaft)). All on by default; independent of upstream's "Block ads, trackers and more". Changes go to the running processes right away and apply from the next page load.
- **Storage:** `Settings.json`, `contentBlockers.responseRewrites` (bool) and `contentBlockers.disabledUserScripts` (file names).
- **Files:** `Libraries/LibWebView/Settings.{h,cpp}`, `Libraries/LibWebView/Application.{h,cpp}` (`user_script_files`, `response_rewrite_rules`, `user_script_settings_changed`), `Libraries/LibWebView/RequestServerManager.{h,cpp}` (`response_rewrites_changed`), `Libraries/LibWebView/HelperProcess.cpp`, `Libraries/LibWebView/WebUI/SettingsUI.{h,cpp}`, `Base/res/ladybird/about-pages/settings.html` + `settings/blocking.js`.

### uBlock Origin scriptlets and lists
- **Commits:** `35b80d0b`
- **What:** The content blocker (upstream's adblock-rust, `Libraries/LibFetch/ContentBlocker/Rust/`) runs uBO's `##+js(...)` scriptlets (`json-prune`, `set-constant`, `trusted-replace-xhr-response` …): the ones that match a page are injected as one script before the page's own scripts (next to the user scripts), wrapped in a function with the `scriptletGlobals` they expect, so they leave no globals behind. Settings → Content blocking has uBO's own lists: uBlock filters, Quick fixes, Privacy, Badware risks, Unbreak (`*.min.txt` from `ublockorigin.github.io/uAssets`, off by default like all lists, updated automatically). Switch "uBlock Origin scriptlets" in the Roqu Browser section (on by default, `contentBlockers.uboScriptlets`).
- **Trusted scriptlets:** only uBO's built-in lists (`Settings::ubo_list_identifiers`) may use them. The rules buffer starts with a line only the browser writes, `! roqu:layout <trusted bytes> <resource bytes>`: uBO's lists come first, the scriptlet resources (JSON) last. Only the first line counts, so a list can't make itself trusted.
- **Scriptlets:** `Base/res/ladybird/ubo-scriptlets.json` (from uBO 1.77.4, 153 scriptlets, 34 trusted; GPL-3.0 like uBO), generated like Brave does: `git clone --depth 1 --branch <newest uBO release> https://github.com/gorhill/uBlock <dir>` then `node Meta/personal/ubo-scriptlets/generate.mjs <dir> Base/res/ladybird/ubo-scriptlets.json` (imports uBO's code, so the user runs it). Regenerate when a new uBO release comes out.
- **Files:** `Libraries/LibFetch/ContentBlocker/Rust/src/lib.rs` (`split_layout`, resources, `rust_content_blocker_injected_script`), `Libraries/LibFetch/Loader/ContentBlocker.{h,cpp}` (`injected_script_for_url`), `Libraries/LibWeb/Page/UserScripts.cpp` (`run_content_blocker_scriptlets`), `Libraries/LibWebView/Application.cpp` (`load_content_blocker_lists`: order + layout line + resources), `Libraries/LibWebView/Settings.{h,cpp}` (lists, switch), `Libraries/LibWebView/WebUI/SettingsUI.{h,cpp}`, `Base/res/ladybird/about-pages/settings/blocking.js`, `UI/cmake/ResourceFiles.cmake`, `Libraries/LibFetch/CMakeLists.txt` (Rust tests).
- **Limits:** All scriptlets run in the page's world (uBO runs a few in an isolated one). Only `##+js` and what upstream already had (network blocking, CSS hiding); `$redirect`, `$removeparam` and the like aren't applied. On YouTube, uBO alone is enough (2026-12-07): the old YouTube ad skip script is removed, Response rewrites can stay off.
- **Test:** `ninja -C Build/release libweb_content_blocker_rust-test`

### Cookie banners
- **Commits:** `91ed63fe`
- **Needs:** User scripts (the loader), Switches for Roqu's blocking.
- **What:** Cookie dialogs are answered by themselves. Mode "Reject, accept only if required" (default): click "Reject"/"Only necessary", or else "Save selection" (the default choice, i.e. only necessary), opening the banner's settings first if that's the only way there; only if none of that exists (pay-or-accept walls, newsletter walls) it accepts so the page can be used. Mode "Accept all": accepts right away. Known consent platforms by their selectors (OneTrust, Cookiebot, Usercentrics incl. shadow DOM, Didomi, Sourcepoint, consentmanager, Quantcast, CookieYes, Complianz, Klaro, Borlabs, TrustArc, Google Funding Choices, Google's consent page), everything else by button texts (German, English, some French/Italian/Spanish/Dutch). Text matches are only clicked inside something that looks like a consent dialog (id/class with cookie/consent/…, or a fixed/dialog overlay that talks about cookies, or a frame of its own about cookies), and links to other pages are never clicked.
- **Switch:** Settings → Content blocking → Roqu Browser → "Cookie banners" with the mode next to it. `Settings.json`: `contentBlockers.cookieBanners` (bool, default on), `contentBlockers.cookieBannersAcceptAll` (bool, default off).
- **Installing:** Nothing to copy: the script is a browser resource (`Base/res/ladybird/cookie-banners.js`); the browser puts it in front of the profile's user scripts and fills in the mode (`ROQU_COOKIE_MODE`).
- **Files:** `Base/res/ladybird/cookie-banners.js` (new), `UI/cmake/ResourceFiles.cmake`, `Libraries/LibWebView/Application.cpp` (`cookie_banner_script`), `Libraries/LibWebView/Settings.{h,cpp}`, `Libraries/LibWebView/WebUI/SettingsUI.{h,cpp}` (`setCookieBanners`), `Base/res/ladybird/about-pages/settings/blocking.js` (`createCookieBannerRow`), `Meta/personal/cookie-banners-test/` (test pages + runner).
- **Tunable:** `SCAN_DURATION_MS` (looks for 30 s after load), `SCAN_INTERVAL_MS`, `SETTINGS_WAIT_MS`, the `KNOWN_PLATFORMS` table and the text patterns at the top of the script.
- **Limits:** One banner per page: the first final click (reject/save/accept) ends the scan. Toggles in a settings panel are not unticked, the panel's default is saved (pre-ticked "legitimate interest" stays). Closed shadow roots and banners that only react to trusted clicks are not handled. Text matching can miss unusual wording; then nothing is clicked (or, in a dialog with only an accept button, it accepts).
- **Test:** `Meta/personal/cookie-banners-test/run.sh` (local pages in an offscreen browser: reject, settings → save, pay wall → accept, Usercentrics shadow DOM, cross-origin Sourcepoint frame, unrelated "Ablehnen" untouched; both modes and off).

### YouTube options (like Untrap)
- **Commits:** `c1875f0b`, `84043251`, `3477c633`, `c672963a`, `f31a5841`
- **What:** Settings → Content blocking has a "YouTube" section below "Roqu Browser", collapsible like the language-specific lists ("Show YouTube options"), with switches in groups, all off by default:
  - Shorts: hide Shorts (shelves, in feeds, search, channel tab, sidebar); open Shorts as normal videos (`/shorts/ID` → `/watch?v=ID`).
  - Home: hide recommendations, topic chips, extra shelves (news, posts …); open Subscriptions instead of Home.
  - Video page: hide suggested videos (their column folds to no width once nothing in it has a height, and opens again when a playlist or the chat comes in; the video's column takes the room), end screen (incl. autoplay countdown), info cards + watermark, comments, description, merch/tickets, Join button, information panels; turn off autoplay.
  - Live streams: hide the live chat (also chat replays; in theater mode also the chat's column beside the player, `#panels-full-bleed-container` while the page has `live-chat-present-and-expanded`; the player takes its width, and a `ResizeObserver` on `#movie_player` passes its growing on as a window resize, so YouTube fits the video to it).
  - Everywhere: hide mixes, extra shelves in search ("People also watched" …), Playables (games), Explore/More from YouTube in the sidebar, the notifications bell.
- **How:** Built-in script `Base/res/ladybird/youtube-options.js` (`@match *://*.youtube.com/*`), loaded like the cookie banner script only while at least one option is on; the browser fills in the chosen options. Hiding is CSS (`display: none`), one rule per selector, so one broken selector doesn't take the others down. Redirects catch clicks before YouTube's own handler and `yt-navigate-finish` after its page moves; autoplay: its switch in the player is clicked off whenever it shows on.
- **Storage:** `Settings.json`: `contentBlockers.youtubeOptions` (array of option names).
- **Files:** `Base/res/ladybird/youtube-options.js` (new), `UI/cmake/ResourceFiles.cmake`, `Libraries/LibWebView/Settings.{h,cpp}` (`youtube_options`, `set_youtube_option`), `Libraries/LibWebView/WebUI/SettingsUI.{h,cpp}` (`setYouTubeOption`), `Libraries/LibWebView/Application.cpp` (`youtube_options_script`), `Base/res/ladybird/about-pages/settings.html` (section, `.youtube-option-group`) + `settings/blocking.js` (`YOUTUBE_OPTION_GROUPS`, `loadYouTubeOptions`), `Meta/personal/youtube-options-test/`.
- **Adding an option:** an entry in `YOUTUBE_OPTION_GROUPS` (`blocking.js`) and its selectors under the same name in `HIDDEN` (or in `BEHAVIOURS`) in the script; the test checks both know the same names.
- **Updating:** When YouTube renames its elements, an option stops working: fix its selectors in `HIDDEN` at the top of the script. The profile's `youtube-debug.user.js` (not in the repo) helps: Alt+Shift+D copies, among other things, `layout`: the watch page's attributes, its containers and what lies across the player's row, with ancestors.
- **Limits:** Untrap's exact option list isn't public (store page behind a consent wall), so the options are our own pick from its areas; no content filters by keyword/channel, presets or schedules. Selectors from YouTube's markup as known on 2026-12-07, only checked against the stand-in page, not live YouTube. The redirects reload the page instead of YouTube's in-page move. Not checked on live YouTube: whether hidden Shorts/mixes leave gaps in the home grid, and whether hiding the topic chips leaves a band at the top; the debug script's `emptyBlocks` (Alt+Shift+D) lists such empty boxes.
- **Test:** `Meta/personal/youtube-options-test/run.sh` (stand-in page on a local server in an offscreen browser: everything hidden with all options on, nothing without, autoplay off, the emptied column folds and opens again for a playlist, both redirects, settings page and script know the same options).

### No close button in the collapsed sidebar
- **Commits:** `f00d88c7`
- **What:** Tabs in the collapsed vertical sidebar no longer show the round close badge on their favicon when hovered (it was too easy to hit by accident). A middle click closes a tab there. Expanded (also while expanded on hover) the close buttons are back.
- **Files:** `UI/Qt/TabBar.cpp` (`place_collapsed_button` in `update_tab_button_geometry`).

### Middle-click bookmarks in menus to open them in a new tab
- **Commits:** `c76b0281`
- **What:** Middle-clicking a bookmark in the bookmarks menu (star in the sidebar strip, Roqu menu → Bookmarks, subfolders) opens it in a new tab, in the background with Shift, as in the bookmarks bar already. Before, QMenu chose the item on the release of any button and opened it in the current tab.
- **Files:** `UI/Qt/Bookmarks.cpp` (`BookmarkMiddleClickFilter`, attached in `create_menu` and `create_folder_menu`; upstream dropped `create_application_menu` on 2026-12-05).
- **Limits:** Bookmarks bar folders keep handling their clicks themselves (their filter runs first).

### Thin, faint scrollbar
- **Commits:** `25c9b36e`
- **What:** The pages' scrollbar is 3 px wide (was 7), 6 px on hover (was 11). The area to grab stays 15 px wide. The thumb is fainter: opacity 80 instead of 128 out of 255.
- **Files:** `Libraries/LibWeb/Painting/ChromeMetrics.h` (`ZOOM_INVARIANT_SCROLL_THUMB_THICKNESS_THIN`, `ZOOM_INVARIANT_SCROLL_THUMB_THICKNESS`), `Libraries/LibWeb/Rust/src/painting/chrome_geometry.rs` (`scrollbar_colors_for_paint`).
- **Limits:** Pages with their own scrollbar color (`scrollbar-color`) keep their color. Upstream layout tests that expect the old width can fail locally.

### Pinned tabs load only when clicked
- **Commits:** `54446a45`
- **What:** When restoring the session (browser start), pinned tabs no longer load right away, but, like all others, only once you select them. Until then they show title and icon from the history and have no WebContent process. Only the last active tab loads right away.
- **Files:** `UI/Qt/BrowserWindow.cpp` (`restore_tabs`).
- **Limits:** Music/notifications in pinned tabs only run once you've clicked them once.

### Bigger vertical tabs
- **Commits:** `931d9a59`
- **What:** Tabs in the sidebar are 40 px tall (was 31), corners with a 10 px radius (was 6), content 12 px from the edge (was 10). Expanded, the titles are 1 pt bigger (the app's full font size instead of 1 pt smaller). Also applies to pinned tabs and "+".
- **Files:** `UI/Qt/TabBar.cpp` (`VERTICAL_TAB_HEIGHT`, `VERTICAL_TAB_RADIUS`, `VERTICAL_TAB_CONTENT_LEADING_INSET`, `title_font` in `paintEvent`).
- **Tunable:** the three constants at the top of `TabBar.cpp`.

### Password manager (import + autofill + saving)
- **Commits:** `d7bf64b8`, `f7b7593d`, `f2a44dd0`, `718277d3`
- **What:** Roqu menu → "Import Passwords…" opens a popover in the browser's style (rounded card at the Roqu button, browsers as tiles, no icons). You pick the browser to import from (Zen, Firefox, LibreWolf, Chrome, Chromium, Brave, Vivaldi, Edge, Safari, Bitwarden, or another CSV with `url`, `username`, `password`). The browser explains how to export the passwords as CSV there, reads the file, and then offers to delete the plain-text CSV. Same site + same username replaces the old entry.
- **Storage:** One entry in the system keyring (Secret Service, here GNOME Keyring, encrypted), created with `secret-tool` (package `libsecret`), attributes `application=org.ladybird.Ladybird type=saved-logins`. View/delete: `secret-tool lookup …` / `secret-tool clear …` or Seahorse. In the browser, the logins live only in memory.
- **Saving:** When you submit a login form (with a filled password field), a popover at the Roqu button asks "Save password for <host>?" ("Not Now" / "Save") if the username is new for the site (a second account too), or "Update password for <host>?" ("Update") if a saved login of the site has that username with another password; nothing if it's saved already. New logins are saved for the exact origin, updates keep the saved login's origin. Logins in two steps (bahn.de: email, "Weiter", then a page with only the password): a form submitted without a password but with a field that says it holds a username (type `email`, or `autocomplete` with `username`/`email`) is reported with an empty password; the UI keeps that username for 10 minutes and saves it with the password of the next step on the same site. A plain search field doesn't count. The login is picked in Rust (`Libraries/LibWeb/Rust/src/html/form.rs`, `report_submitted_login`/`submitted_login`): username = last filled text/email/tel field before the first password field (may be empty), password = last filled password field (the new one on change-password forms). It is read before the submit event fires, so pages that cancel it and log in by script are caught too. Only trusted submissions (`requestSubmit`, button, Enter), not `form.submit()`; top-level documents only.
- **Filling:** After each page load, the page gets the logins of its site: every host of its registrable domain (from LibURL's public suffix list; `accounts.bahn.de` gets the one saved for `www.bahn.de`, like Bitwarden's default), or only its own host where there is none (IP addresses). Its own host's logins come first, then by last use. One saved for `http://` also on `https://`, never the other way around. The best login fills empty password fields, the text field before them with the username, and fields with `autocomplete="username"` (two-step logins); forms that appear up to 60 s after loading too. Focusing (or clicking) a login field shows a list of the site's accounts below it (when there are several, or the field is empty), with the saved host if it's another one; a click, or the arrow keys and Enter, fills that account in, replacing what's there. Escape, leaving the field, scrolling or resizing closes it. The list is a closed shadow root, usernames only as text. The script checks the origin in the page once more. Pages that finish before the keyring are filled afterwards.
- **Matching in Rust:** `Libraries/LibWebView/Rust/src/saved_logins.rs` (`matching_logins`, `submitted_login_change`, C ABI `webview_matching_saved_logins`, `webview_submitted_login_change`); C++ (`SavedLogins.cpp`) only splits the origins and gets each one's registrable domain.
- **Files:** `Libraries/LibWebView/SavedLogins.{h,cpp}` (new: reading CSV, JSON, fill script), `UI/Qt/PasswordStore.{h,cpp}` (new: keyring, import popover `PasswordImportPopover`, `offer_to_save`), `Libraries/LibWeb/Rust/src/html/form.rs` + `dom/hooks.rs` (hook `login_submitted`), `Libraries/LibWeb/DOM/Node.cpp` + `Page/Page.h`, `Services/WebContent/{WebContentClient.ipc,PageClient.*}`, `Libraries/LibWebView/{WebContentPage.*,ViewImplementation.h}`, `Services/Hub/{HubClient.ipc,View.cpp}`, `UI/Qt/{HubConnection.*,RemoteView.h}` (message `submit_login` from the page to the UI), `UI/Qt/ChromeStyle.cpp` (`password_import_popover_style_sheet`), `UI/Qt/Tab.cpp` (`on_load_finish`), `UI/Qt/BrowserWindow.cpp` (menu item), `UI/Qt/Application.cpp` (loading at start), `Services/Hub/HubServer.ipc` + `ConnectionFromUI.{h,cpp}` (IPC `view_run_javascript`), `Tests/LibWebView/TestSavedLogins.cpp` (test).
- **Limits:** "Not Now" isn't remembered (asked again on the next login), no "Never for this site". Logins without a `<form>` (pure script) aren't seen. The last use of a login counts for the order only until the browser restarts (written to the keyring with the next saved login, as writing on every login would block the window). On the second step of a two-step login, the best login's password is filled, not necessarily that of the username typed in the first step (the list lets you pick). All of a site's logins are in the page's script once it loads, as the filled one already was. No logins in iframes, no HTTP auth dialogs. No password list in the UI.
- **Test:** `cd Tests/LibWebView && for t in firefox_csv other_browsers_csv round_trip_and_merge fill_script submitted_login_change; do ../../Build/release/bin/TestLibWebView $t; done`; matching: `ninja -C Build/release libwebview_rust-test` (`saved_logins::tests`); saving: `ninja -C Build/release libweb_rust-test` (`html::form::tests::finds_the_submitted_login`, also the username step); in the browser: `Meta/personal/saved-logins-test/run.sh` (offscreen, stub keyring with two accounts: the one used last is filled, the list shows, the other is chosen with the keys, the username step gets the username).

### Roqu Browser (name + logo)
- **Commits:** `867a624a`, `1b4ea379`, `2da4a6f6`, `ea67be49`, `9c092cb0`, `fec85ec4`, `1cd2098c`, `cfbd9e19`, `1d240c3a`, `4028716f`, `98531179`
- **What:** Everywhere you read it, the browser is called "Roqu Browser": window titles, menus, dialogs, popovers, internal pages (Welcome, About, Settings …), notifications, media controls, launcher. The logo, a pixel-art head of an ancient Greek marble statue (`~/Pictures/ancient-greek-marble-statue-head.aseprite`, 32×32) on a rounded pink tile (`#f5b8cf`), replaces the Ladybird loop (before: frog `cute-frog-head.aseprite`) in the menu button, as window/app icon, as the internal pages' favicon and on the Welcome and About pages. The About page says "built on Ladybird".
- **Stays "Ladybird":** user agent and client hints (web compatibility), app ID `org.ladybird.Ladybird`, profile and data paths (`~/.config/Ladybird/…`, existing profiles keep working), crash and webcompat reports (they go to the Ladybird project), copyright and license notices, code identifiers, Ladybird's own files and folders (`Base/res/ladybird/`, `LadybirdButton`, `ladybird.qrc`, `Meta/ladybird.py` …), so upstream changes still apply cleanly. Only files that exist only in Roqu, or whose content is entirely Roqu's, are renamed (logo images, README).
- **Files:** `README.md` (Roqu Browser with logo, "based on Ladybird", list of features), `UI/Icons/roqu-browser{,-private}.png` (256 px, nearest neighbor), `Base/res/icons/48x48/app-browser.png`, `Meta/CMake/freedesktop/org.ladybird.Ladybird.{svg,desktop}`, `Base/res/ladybird/about-pages/{welcome,version}.html` + `welcome.css` (logo as inline SVG, one rect per pixel run), `UI/Qt/LadybirdButton.{h,cpp}` (logo instead of `paint_logomark`; the menu button is only the logo on the pink tile, 26 px, the head almost fills the tile (as in all icons: `LOGO_IN_TILE` in `Meta/roqu_icons.py`), without frame and chevron, with a hand cursor; while the menu is open, the head looks surprised with big comedy eyes and an open mouth: closed = `UI/Icons/roqu-browser.png`, open = `UI/Icons/roqu-browser-surprised.png` = frame 2 of the .aseprite file), `Libraries/LibCore/CMakeLists.txt` (`browser_product_name`), texts in `UI/Qt/*.cpp`, `Base/res/ladybird/about-pages/**`, `Libraries/LibWebView/{MediaSessionCoordinator,NotificationFreedesktopArguments}.cpp`.
- **macOS:** App icon = logo on the pink tile on Apple's grid (iconset), the tile's color for macOS 26 in `icon.json`, plus the layers for macOS 26 (`UI/Icons/macos/AppIcon.icon/Assets/mark*.svg`, the tile there comes from `icon.json`). `UI/Info.plist`: name, menu name and permission texts "Roqu Browser". The installed bundle is called "Roqu Browser.app" (`UI/cmake/InstallRules.cmake`, `ladybird_bundle`; all paths from it quoted because of the space); in the build folder it stays `Ladybird.app` (developer scripts). Downloads: Gatekeeper says "Roqu Browser"; passkeys in the keychain are called "Roqu Browser passkey for …".
- **Windows:** .exe icon = logo on the pink tile from `UI/Icons/windows/icon_{16…256}.png` (`UI/CMakeLists.txt`). `UI/ladybird.rc.in`: program name/description "Roqu Browser" (taskbar). Installer (`Meta/CMake/cpack_project_config.cmake`): name, folder, Start menu "Roqu Browser", own AppId `org.roqu.RoquBrowser` (never overwrites a real Ladybird).
- **Changing the logo:** `python3 Meta/roqu_icons.py ~/Pictures/ancient-greek-marble-statue-head.aseprite --background '#f5b8cf'` (`--background` = the tile's color; without it, the logo stands alone) rebuilds all icons for Linux, macOS, Windows and the logo on the Welcome/About pages (needs `python-pillow` and `aseprite`). Locally, then copy `Meta/CMake/freedesktop/org.ladybird.Ladybird.svg` to `~/.local/share/icons/hicolor/scalable/apps/`.
- **Limits:** After each rebase, new upstream texts can say "Ladybird" again; rename the new places too. The macOS and Windows parts are only checked on Linux (build, test install, valid Info.plist, ICO with all 7 sizes); not yet built on a Mac/Windows machine.

### "+" centered in the expanded sidebar
- **Commits:** `07b40843`
- **What:** The New Tab button ("+") below the vertical tabs shows its plus in the middle of the row instead of on the left, where tabs have their icon. Collapsed, it was already centered.
- **Files:** `UI/Qt/TabBar.cpp` (`NewTabButton::paintEvent`, `icon_rect`).

### Compact top bar
- **Commits:** `d1714b8b`, `e790f9ee`
- **What:** With "Tabs on top", Settings → Appearance has a "Compact mode" switch below the layouts. When on, there is only one row: Roqu button (+ tab search), Back/Forward/Reload, a narrow address field (18% of the window width, at least 200 px) with its buttons, then the tabs and "+". No toolbar row below. Like Helium's compact mode. Everything sits on one line: Roqu button, toolbar and window controls are centered in the row, the tabs start at its top, so tab titles and the address are at the same height (the selected tab still reaches down to the page). Ctrl+L still opens the floating address field in the middle; its place in the row stays empty meanwhile. The other layouts ignore the switch.
- **Switch:** `Settings.json`: `tabs.compactTopBar` (bool, default off). Also takes effect right away when switched.
- **Files:** `Libraries/LibWebView/Settings.{h,cpp}` (`compact_top_bar`), `Base/res/ladybird/about-pages/settings.html` + `settings/tabs.js` (switch, only shown with tabs on top), `UI/Qt/BrowserWindow.cpp` (passes it on), `UI/Qt/TabBar.{cpp,h}` (`set_compact_top_bar`, toolbar in the tab strip row and the row's alignment in `rebuild_layout_for_horizontal_tabs`, no toolbar row in the page column, room for it in `update_tab_layout`), `UI/Qt/WindowToolbar.{cpp,h}` (`set_compact_field_width`: fixed field width, `inTabStrip` property: no background or bottom line; the field's panel rests on the strip's color), `UI/Qt/ChromeStyle.cpp` (style for `inTabStrip`).
- **Tunable:** `COMPACT_FIELD_WIDTH_FRACTION`, `COMPACT_FIELD_MINIMUM_WIDTH`, `COMPACT_TOOLBAR_TABS_GAP` at the top of `TabBar.cpp`.
- **Limits:** The row is a little taller than the normal tab strip (the toolbar's 40 px instead of 35 px). The welcome page and the window's "Tab Layout" menu don't offer the switch. Narrow windows give the tabs little room, as the field keeps its 200 px.

### Releases with installers (GitHub Actions)
- **Commits:** `320458fa`, `07fa100d`, `e2b26d28`
- **What:** `.github/workflows/roqu-release.yml` builds Roqu Browser on GitHub's own (free) runners: Linux x86_64 as an AppImage (built in an Ubuntu 24.04 container, so it runs on that glibc and newer), macOS arm64 as a `.dmg` (signed ad hoc only, not notarized: first start needs "Open Anyway" in System Settings). With the packages go the source archives of the LGPL libraries in them.
- **Releasing:** tag the commit with `v<Ladybird version>.<Roqu release>`, e.g. `git tag v2026.49.2.1 && git push origin v2026.49.2.1`. The workflow then publishes a GitHub release with the AppImage, its `.zsync`, the `.dmg` and the LGPL sources. Running the workflow by hand (Actions → Roqu Release → Run workflow, or `gh workflow run roqu-release.yml --repo simonroqu/roqu-browser`) only builds, as artifacts of the run, with version `0.0.0.<run number>`.
- **Off in these builds:** Ladybird's update check and Sparkle (`-DLADYBIRD_ENABLE_UPDATE_CHECK=OFF -DLADYBIRD_ENABLE_SPARKLE=OFF`), because they would offer Ladybird's releases and, on macOS, replace Roqu with Ladybird.
- **Changed for Roqu:** `.github/actions/setup/action.yml` (newest installed Xcode instead of 27, which GitHub's runners don't have), `Meta/package-appimage.sh` (file name `roqu-browser-…`, AppImageUpdate looks in Roqu's GitHub releases, zsync file written next to the AppImage instead of the current directory), `Meta/generate-licenses.py` (LGPL source links from `THIRD_PARTY_SOURCES_URL`, which the workflow sets to the release; Roqu's repo as the source code), README (download section). `.github/dependabot.yml` removed (weekly PRs for Ladybird's actions).
- **Caching:** vcpkg's binary cache (Qt, Skia, FFmpeg …) is saved right after configuring, even if the build fails, so a rerun after a timeout (6 h per job) starts from there.
- **Clang:** The release builds use Clang, the local build GCC. Clang adds `-Wexit-time-destructors` for the libraries (errors, like every warning): use `NeverDestroyed` for function-local statics there. Check changed files with Clang before tagging a release.
- **Limits:** No Windows (Ladybird doesn't release for Windows yet), no Linux arm64, no Intel Mac, no .deb/.rpm (they would clash with Ladybird's packages). Ladybird's own workflows stay in the repo but only run in Ladybird's repository.

## Local build fixes

### Rust deprecations not as errors
- **Commits:** `ab3ffd9b`
- **What:** `-Adeprecated` in `Meta/CMake/rust_crate.cmake`, because the system Rust (1.99) is newer than the one pinned in `rust-toolchain.toml` (1.98).
- **Remove** as soon as the versions match again.
