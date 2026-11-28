// ==UserScript==
// @name         YouTube Ad Skip
// @match        *://*.youtube.com/*
// @run-at       document-start
// @grant        none
// ==/UserScript==
(() => {
    // Remove ads from the player data before the player sees it: no ad is scheduled, so there is nothing
    // to skip (same idea as uBO's json-prune on youtube.com).
    const AD_KEYS = ['adPlacements', 'playerAds', 'adSlots', 'adBreakHeartbeatParams'];
    const pruneAds = value => {
        if (value && typeof value === 'object')
            for (const target of [value, value.playerResponse])
                if (target && typeof target === 'object')
                    for (const key of AD_KEYS)
                        delete target[key];
        return value;
    };
    // Proxies keep toString() native-looking, in case YouTube checks for patched functions.
    JSON.parse = new Proxy(JSON.parse, { apply: (fn, self, args) => pruneAds(Reflect.apply(fn, self, args)) });
    Response.prototype.json = new Proxy(Response.prototype.json, {
        apply: (fn, self, args) => Reflect.apply(fn, self, args).then(pruneAds),
    });
    // First page load: the player data is an inline `var ytInitialPlayerResponse = {...}`, not JSON.parse.
    let initialPlayerResponse;
    Object.defineProperty(window, 'ytInitialPlayerResponse', {
        configurable: true,
        get: () => initialPlayerResponse,
        set: value => { initialPlayerResponse = pruneAds(value); },
    });

    // Fallback for ads that still get through (e.g. stitched into the stream server-side).
    // Ladybird only offers this to user scripts while they start; kept in this scope so the page cannot reach it.
    // YouTube ignores clicks that are not trusted, so the skip button needs a real one.
    const trustedClick = window.ladybirdTrustedClick ?? (element => element.click());
    let lastPlayPress = 0;
    // ponytail: polling every 250 ms, MutationObserver if it ever costs anything noticeable
    setInterval(() => {
        // Anti-adblock popup ("Werbeblocker sind auf YouTube nicht erlaubt"): its close button only works after a
        // while and it pauses the video. Remove it with its backdrop and play on.
        const enforcement = document.querySelector('ytd-enforcement-message-view-model');
        if (enforcement) {
            (enforcement.closest('tp-yt-paper-dialog') ?? enforcement).remove();
            document.querySelector('tp-yt-iron-overlay-backdrop')?.remove();
            document.querySelector('.html5-main-video')?.play();
        }
        const player = document.querySelector('.html5-video-player.ad-showing');
        if (!player)
            return;
        const video = player.querySelector('video');
        if (video && isFinite(video.duration) && video.currentTime < video.duration)
            video.currentTime = video.duration;
        // Also covers the end screen after an ad, which otherwise counts down for seconds.
        const skip = player.querySelector('.ytp-skip-ad-button');
        if (skip && skip.offsetParent)
            trustedClick(skip);
        // An ad can stop at its end with no skip button at all; pressing play ("Erneut abspielen") moves on.
        // At most every 2 s, so a slow player is not toggled back and forth.
        else if (player.classList.contains('ended-mode') && Date.now() - lastPlayPress > 2000) {
            lastPlayPress = Date.now();
            trustedClick(player.querySelector('.ytp-play-button'));
        }
    }, 250);
})();
