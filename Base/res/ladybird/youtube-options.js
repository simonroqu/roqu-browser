// ==UserScript==
// @name        YouTube options
// @match       *://*.youtube.com/*
// @match       http://127.0.0.1:8767/*
// ==/UserScript==

// Roqu Browser hides parts of YouTube and changes some of its behaviour, by the options chosen in Settings → Content
// blocking → YouTube. The browser loads this script into every page and frame while at least one option is on, and
// fills in the chosen options' names below.
(() => {
    "use strict";

    // NB: The local server of Meta/personal/youtube-options-test/ stands in for YouTube.
    const isTest = location.host === "127.0.0.1:8767";
    if (!/(^|\.)youtube\.com$/.test(location.hostname) && !isTest) return;

    const OPTIONS = new Set(/*ROQU_YOUTUBE_OPTIONS*/[]);

    // What each option hides. YouTube renames its elements now and then; when an option stops working, its selectors
    // here are what to fix. Each selector is a rule of its own, so one YouTube no longer matches (or this engine can't
    // parse) leaves the others working.
    const HIDDEN = {
        hideShorts: [
            "ytd-reel-shelf-renderer",
            "ytd-rich-shelf-renderer[is-shorts]",
            "ytd-rich-section-renderer:has(ytd-rich-shelf-renderer[is-shorts])",
            "ytd-rich-section-renderer:has(ytm-shorts-lockup-view-model, ytm-shorts-lockup-view-model-v2)",
            "grid-shelf-view-model:has(ytm-shorts-lockup-view-model, ytm-shorts-lockup-view-model-v2)",
            "ytm-shorts-lockup-view-model",
            "ytm-shorts-lockup-view-model-v2",
            'ytd-rich-item-renderer:has(a[href^="/shorts/"])',
            'ytd-video-renderer:has(a[href^="/shorts/"])',
            'ytd-grid-video-renderer:has(a[href^="/shorts/"])',
            'ytd-compact-video-renderer:has(a[href^="/shorts/"])',
            'yt-lockup-view-model:has(a[href^="/shorts/"])',
            'ytd-guide-entry-renderer:has(a[title="Shorts"])',
            'ytd-mini-guide-entry-renderer[aria-label="Shorts"]',
            'yt-tab-shape[tab-title="Shorts"]',
        ],
        homeFeed: ['ytd-browse[page-subtype="home"] ytd-rich-grid-renderer'],
        // NB: YouTube marks the home page (page-subtype) only after it has drawn the chips; html[roqu-home] is set from the
        //     address before that.
        homeChips: [
            "html[roqu-home] ytd-feed-filter-chip-bar-renderer",
            "html[roqu-home] #chips-wrapper",
            'ytd-browse[page-subtype="home"] ytd-feed-filter-chip-bar-renderer',
            'ytd-browse[page-subtype="home"] #chips-wrapper',
        ],
        homeShelves: ['ytd-browse[page-subtype="home"] ytd-rich-section-renderer'],
        mixes: [
            "ytd-radio-renderer",
            "ytd-compact-radio-renderer",
            'ytd-rich-item-renderer:has(a[href*="start_radio=1"])',
            'ytd-video-renderer:has(a[href*="start_radio=1"])',
            'yt-lockup-view-model:has(a[href*="start_radio=1"])',
        ],
        related: ["ytd-watch-flexy #related", "ytd-watch-next-secondary-results-renderer"],
        endScreen: [
            ".ytp-endscreen-content",
            ".html5-endscreen",
            ".ytp-ce-element",
            ".ytp-autonav-endscreen-countdown-overlay",
            ".ytp-fullscreen-grid",
        ],
        cards: [".ytp-cards-teaser", ".ytp-cards-button", ".iv-branding"],
        comments: [
            "ytd-watch-flexy #comments",
            'ytd-engagement-panel-section-list-renderer[target-id="engagement-panel-comments-section"]',
        ],
        description: ["ytd-watch-metadata #description"],
        merch: ["ytd-merch-shelf-renderer", "ytd-ticket-shelf-renderer", "#ticket-shelf", "#offer-module"],
        infoPanels: [
            "#clarify-box",
            "ytd-clarification-renderer",
            "ytd-info-panel-container-renderer",
            "ytd-info-panel-content-renderer",
        ],
        joinButton: ["#sponsor-button"],
        // NB: In theater mode YouTube keeps a column beside the player for the chat, which would stay as a black bar.
        liveChat: [
            "ytd-watch-flexy #chat",
            "ytd-live-chat-frame",
            "#chat-container",
            "ytd-watch-flexy[live-chat-present-and-expanded] #panels-full-bleed-container",
        ],
        searchShelves: [
            "ytd-search ytd-shelf-renderer",
            "ytd-search ytd-horizontal-card-list-renderer",
            "ytd-search grid-shelf-view-model",
        ],
        // NB: Explore's first entries are YouTube's own channels for music and live streams and its movie store; the rest
        //     only exists once "Show more" is clicked.
        explore: [
            'ytd-guide-section-renderer:has(a[href^="/feed/trending"], a[href^="/feed/explore"], a[href^="/gaming"], a[href="/feed/storefront"])',
            'ytd-guide-section-renderer:has(a[href="/channel/UC-9-kyTW8ZkZNDHQJ6FgpwQ"], a[href="/channel/UC4R8DWoMoI7CAwX8_LjQHig"])',
            'ytd-guide-section-renderer:has(a[href="/premium"], a[href^="https://music.youtube.com"], a[href^="https://www.youtubekids.com"])',
            'ytd-mini-guide-entry-renderer:has(a[href^="/feed/explore"], a[href^="/feed/trending"])',
        ],
        playables: [
            'ytd-guide-entry-renderer:has(a[href^="/playables"])',
            'ytd-mini-guide-entry-renderer:has(a[href^="/playables"])',
            'ytd-rich-section-renderer:has(a[href^="/playables"])',
            'ytd-rich-item-renderer:has(a[href^="/playables"])',
        ],
        notifications: ["ytd-notification-topbar-button-renderer"],
    };

    // What else each option changes in YouTube's style, as whole rules.
    const RESTYLED = {
        // The header's frosted glass is as tall as the header and the chips; without the chips, its lower half would
        // lie over the first row of videos.
        homeChips: [
            "html[roqu-home] #frosted-glass.with-chipbar { height: var(--ytd-masthead-height, 56px) !important; }",
        ],
        // The player takes the room of the theater mode's chat column.
        liveChat: [
            "ytd-watch-flexy[live-chat-present-and-expanded] #player-full-bleed-container { width: 100% !important; max-width: none !important; flex: 1 1 auto !important; }",
        ],
    };

    // A column of the watch page that has nothing left to show is folded to no width, and the video's column takes its
    // room. It isn't hidden, so what comes into it later (a playlist, the chat) still has a height to be noticed by.
    const EMPTY_COLUMN_CSS = [
        "ytd-watch-flexy #secondary[roqu-empty] { width: 0 !important; min-width: 0 !important; max-width: 0 !important; flex: 0 0 0 !important; padding: 0 !important; margin: 0 !important; overflow: hidden !important; }",
        "ytd-watch-flexy:has(#secondary[roqu-empty]) #primary { max-width: none !important; flex: 1 1 auto !important; }",
    ];

    // Options that change what YouTube does rather than what it shows.
    const BEHAVIOURS = ["shortsAsVideos", "homeToSubscriptions", "noAutoplay", "resumeSaved"];

    // How often a watch page is checked for autoplay switching itself back on.
    const AUTOPLAY_CHECK_INTERVAL_MS = 1000;
    // How often the page is checked for a new player, as YouTube replaces it between some of its pages, and for a
    // column that has become empty or has something to show again.
    const LAYOUT_CHECK_INTERVAL_MS = 1000;

    const css = [
        ...Object.entries(HIDDEN)
            .filter(([name]) => OPTIONS.has(name))
            .flatMap(([, selectors]) => selectors.map(selector => `${selector} { display: none !important; }`)),
        ...Object.entries(RESTYLED)
            .filter(([name]) => OPTIONS.has(name))
            .flatMap(([, rules]) => rules),
        ...EMPTY_COLUMN_CSS,
    ].join("\n");

    // NB: At document start the page may have no root element yet, which the style waits for.
    const addStyle = () => {
        const root = document.documentElement;
        if (!root) {
            const observer = new MutationObserver(() => {
                if (!document.documentElement) return;
                observer.disconnect();
                addStyle();
            });
            observer.observe(document, { childList: true });
            return;
        }
        const style = document.createElement("style");
        style.id = "roqu-youtube-options";
        style.textContent = css;
        root.append(style);
        markHome(location.href);
    };

    // Marks the root while the page is YouTube's home page, from its address, so rules for the home page hold from
    // the first frame. YouTube moves between its pages without loading them: yt-navigate-start says where to, before
    // the new page draws.
    const markHome = url => {
        const path = new URL(url, location.href).pathname;
        document.documentElement?.toggleAttribute("roqu-home", path === "/" || (isTest && path === "/home/"));
    };
    window.addEventListener("yt-navigate-start", event => markHome(event.detail?.url ?? location.href));
    window.addEventListener("yt-navigate-finish", () => markHome(location.href));
    window.addEventListener("popstate", () => markHome(location.href));

    if (css) addStyle();

    // The page a URL leads to instead, or null where it stays.
    const redirectFor = url => {
        if (OPTIONS.has("shortsAsVideos")) {
            const shorts = url.pathname.match(/^\/shorts\/([\w-]+)/);
            if (shorts) return `/watch?v=${shorts[1]}`;
        }
        if (OPTIONS.has("homeToSubscriptions") && url.pathname === "/") return "/feed/subscriptions";
        return null;
    };

    const redirectIfNeeded = () => {
        const target = redirectFor(new URL(location.href));
        if (target) location.replace(target);
    };

    if (OPTIONS.has("shortsAsVideos") || OPTIONS.has("homeToSubscriptions")) {
        redirectIfNeeded();
        // YouTube moves between its pages without loading them, so the move is caught at the click, before YouTube's
        // own handler sees it, and after it, for moves that don't start with a click.
        document.addEventListener(
            "click",
            event => {
                if (event.button !== 0 || event.ctrlKey || event.metaKey || event.shiftKey || event.altKey) return;
                const link = event.target instanceof Element ? event.target.closest("a[href]") : null;
                if (!link) return;
                const url = new URL(link.href, location.href);
                if (!/(^|\.)youtube\.com$/.test(url.hostname) && url.host !== location.host) return;
                const target = redirectFor(url);
                if (!target) return;
                event.preventDefault();
                event.stopImmediatePropagation();
                location.assign(target);
            },
            true
        );
        window.addEventListener("yt-navigate-finish", redirectIfNeeded);
    }

    // Whether everything in a column is hidden or empty: nothing in it takes up any height.
    const isEmptyColumn = column => {
        const inner = column.querySelector(":scope > #secondary-inner") ?? column;
        return [...inner.children].every(child => child.getBoundingClientRect().height < 1);
    };

    // YouTube fits the video to its player when the window resizes, not when the player does, as it does once a column
    // beside it is gone. So the player growing or shrinking is passed on as a resize of the window.
    let observedPlayer = null;
    const playerObserver = new ResizeObserver(() => window.dispatchEvent(new Event("resize")));
    setInterval(() => {
        // NB: Only once the suggestions are hidden can the column be empty for good, rather than not filled yet.
        const secondary = OPTIONS.has("related") ? document.querySelector("ytd-watch-flexy #secondary") : null;
        if (secondary) {
            const empty = isEmptyColumn(secondary);
            if (secondary.hasAttribute("roqu-empty") !== empty) secondary.toggleAttribute("roqu-empty", empty);
        }
        const player = document.getElementById("movie_player");
        if (!player || player === observedPlayer) return;
        playerObserver.disconnect();
        playerObserver.observe(player);
        observedPlayer = player;
    }, LAYOUT_CHECK_INTERVAL_MS);

    // YouTube remembers autoplay as a switch in its player, which is turned off whenever it shows on.
    if (OPTIONS.has("noAutoplay")) {
        setInterval(() => {
            if (!location.pathname.startsWith("/watch")) return;
            const toggle = document.querySelector('.ytp-autonav-toggle-button[aria-checked="true"]');
            if (toggle) toggle.click();
        }, AUTOPLAY_CHECK_INTERVAL_MS);
    }

    // A video opened from a thumbnail has the position of back then in its address (&t=…s), which a reload would jump to
    // instead of the one YouTube saved since. Once the video plays from there, the time leaves the address; YouTube's
    // own state of the page stays.
    if (OPTIONS.has("resumeSaved")) {
        setInterval(() => {
            if (!location.pathname.startsWith("/watch")) return;
            const url = new URL(location.href);
            if (!url.searchParams.has("t") || !(document.querySelector("video")?.currentTime > 0)) return;
            url.searchParams.delete("t");
            history.replaceState(history.state, "", url);
        }, LAYOUT_CHECK_INTERVAL_MS);
    }

    // NB: For the test, which checks that the settings page and this script know the same options.
    if (isTest) window.roquYouTubeOptionNames = [...Object.keys(HIDDEN), ...BEHAVIOURS];
})();
