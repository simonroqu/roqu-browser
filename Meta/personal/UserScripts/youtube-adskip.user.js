// ==UserScript==
// @name         YouTube Ad Skip
// @match        *://*.youtube.com/*
// @run-at       document-start
// @grant        none
// ==/UserScript==
(() => {
    // ponytail: ad data (adPlacements etc.) is left in, except in a video reloaded after a block (see below): YouTube
    // notices missing ads, then delays the video by about their length and stops autoplay. Ads are skipped instead.
    // Ladybird only offers this to user scripts while they start; kept in this scope so the page cannot reach it.
    // YouTube ignores clicks that are not trusted, so the skip button needs a real one.
    const trustedClick = window.ladybirdTrustedClick ?? (element => element.click());
    let lastPlayPress = 0;
    // Where the video itself (not an ad) was last, so a reload can go on from there.
    let lastVideo = { id: null, time: 0 };
    const videoId = () => {
        const url = new URL(location.href);
        return url.searchParams.get('v') ?? url.pathname;
    };
    // YouTube's anti-adblock block ("Werbeblocker sind auf YouTube nicht erlaubt") stops the video for good: the
    // player is left without a source, behind an error page. Loading the page again mostly plays it, without the ad.
    // ponytail: at most once per video in 10 minutes (sessionStorage), so it can never turn into a loop of requests.
    const RELOAD_KEY = 'adskip-reloaded';
    const RELOAD_WINDOW_MS = 10 * 60 * 1000;
    const parseJSON = JSON.parse.bind(JSON);
    const recentReloads = () => {
        const reloads = parseJSON(sessionStorage.getItem(RELOAD_KEY) ?? '{}');
        return Object.keys(reloads).filter(id => Date.now() - reloads[id] < RELOAD_WINDOW_MS);
    };
    const wasReloadedAfterBlock = (id = videoId()) => recentReloads().includes(id);

    // In a video reloaded after a block, the ad data is removed from the player data before the player sees it, so
    // no ad plays (same idea as uBO's json-prune). Only then: hooking YouTube's data is something it could notice.
    // The video itself is matched by the id in the player data, so other videos in the tab keep their ads.
    const AD_KEYS = ['adPlacements', 'playerAds', 'adSlots', 'adBreakHeartbeatParams'];
    const pruneAds = value => {
        for (const target of [value, value?.playerResponse]) {
            if (target && typeof target === 'object' && wasReloadedAfterBlock(target.videoDetails?.videoId))
                for (const key of AD_KEYS)
                    delete target[key];
        }
        return value;
    };
    const prunesAds = recentReloads().length > 0;
    if (prunesAds) {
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
    }
    // Without its ads, YouTube doesn't start the video by itself, so play is pressed once.
    let pressedPlayAfterPrune = false;
    // An ad the script muted, to hear the video again once it is over.
    let mutedAd = null;
    const reloadAfterBlock = () => {
        const url = new URL(location.href);
        const id = videoId();
        const reloads = parseJSON(sessionStorage.getItem(RELOAD_KEY) ?? '{}');
        if (Date.now() - (reloads[id] ?? 0) < RELOAD_WINDOW_MS)
            return false;
        reloads[id] = Date.now();
        sessionStorage.setItem(RELOAD_KEY, JSON.stringify(reloads));
        if (lastVideo.id === id && lastVideo.time >= 1)
            url.searchParams.set('t', `${Math.floor(lastVideo.time)}s`);
        location.replace(url.href);
        return true;
    };
    // ponytail: polling every 250 ms, MutationObserver if it ever costs anything noticeable
    setInterval(() => {
        if (document.querySelector('ytd-enforcement-message-view-model') && reloadAfterBlock())
            return;
        // The anti-adblock popup once it can't be reloaded away (close button only works after a while), and the
        // "YouTube Premium" upsell popups: they pause the video. Remove them with their backdrop and play on.
        const popup = document.querySelector(
            'ytd-enforcement-message-view-model, yt-upsell-dialog-renderer, ytd-mealbar-promo-renderer, yt-mealbar-promo-renderer');
        if (popup) {
            (popup.closest('tp-yt-paper-dialog') ?? popup).remove();
            document.querySelector('tp-yt-iron-overlay-backdrop')?.remove();
            document.querySelector('.html5-main-video')?.play();
        }
        const player = document.querySelector('.html5-video-player.ad-showing');
        if (!player) {
            if (mutedAd) {
                mutedAd.muted = false;
                mutedAd = null;
            }
            const main = document.querySelector('.html5-main-video');
            if (main && main.currentTime > 0)
                lastVideo = { id: videoId(), time: main.currentTime };
            // Once the video played, by itself or not, a pause is the user's.
            if (main && !main.paused)
                pressedPlayAfterPrune = true;
            if (prunesAds && !pressedPlayAfterPrune && main && main.paused && main.readyState >= 3 && wasReloadedAfterBlock()) {
                pressedPlayAfterPrune = true;
                trustedClick(document.querySelector('.ytp-play-button'));
            }
            return;
        }
        const video = player.querySelector('video');
        // YouTube can take the seek below for an ad blocker and block the video. After it did that once, an ad that
        // still gets into the reloaded video (one in the stream itself) plays out muted, skipped as soon as it lets.
        if (video && wasReloadedAfterBlock()) {
            if (!video.muted) {
                video.muted = true;
                mutedAd = video;
            }
        }
        // Seek to just before the end and let it play out: a seek straight to the end can leave it paused at the
        // last frame without "ended" (stuck at 0:06 / 0:06, play icon), so YouTube never moves on.
        else if (video && isFinite(video.duration)) {
            if (video.currentTime < video.duration - 0.1)
                video.currentTime = video.duration - 0.1;
            if (video.paused)
                video.play();
        }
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
