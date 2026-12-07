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
        homeChips: [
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
        // NB: In theater mode the chat sits in a column of its own beside the player, which would stay as a black bar.
        liveChat: [
            "ytd-watch-flexy #chat",
            "ytd-live-chat-frame",
            "#chat-container",
            "ytd-watch-flexy #panels-full-bleed-container:has(ytd-live-chat-frame)",
        ],
        searchShelves: [
            "ytd-search ytd-shelf-renderer",
            "ytd-search ytd-horizontal-card-list-renderer",
            "ytd-search grid-shelf-view-model",
        ],
        explore: [
            'ytd-guide-section-renderer:has(a[href^="/feed/trending"], a[href^="/feed/explore"], a[href^="/gaming"])',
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

    // Options that change what YouTube does rather than what it shows.
    const BEHAVIOURS = ["shortsAsVideos", "homeToSubscriptions", "noAutoplay"];

    // How often a watch page is checked for autoplay switching itself back on.
    const AUTOPLAY_CHECK_INTERVAL_MS = 1000;

    const css = Object.entries(HIDDEN)
        .filter(([name]) => OPTIONS.has(name))
        .flatMap(([, selectors]) => selectors.map(selector => `${selector} { display: none !important; }`))
        .join("\n");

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
    };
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

    // YouTube remembers autoplay as a switch in its player, which is turned off whenever it shows on.
    if (OPTIONS.has("noAutoplay")) {
        setInterval(() => {
            if (!location.pathname.startsWith("/watch")) return;
            const toggle = document.querySelector('.ytp-autonav-toggle-button[aria-checked="true"]');
            if (toggle) toggle.click();
        }, AUTOPLAY_CHECK_INTERVAL_MS);
    }

    // NB: For the test, which checks that the settings page and this script know the same options.
    if (isTest) window.roquYouTubeOptionNames = [...Object.keys(HIDDEN), ...BEHAVIOURS];
})();
