// ==UserScript==
// @name         YouTube Ad Skip
// @match        *://*.youtube.com/*
// @run-at       document-start
// @grant        none
// ==/UserScript==
(() => {
    // ponytail: no pruning of ad data (adPlacements etc.). YouTube notices the missing ads, then delays the video
    // and stops autoplay. Ads are scheduled normally and skipped below.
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
    const wasReloadedAfterBlock = () => {
        const reloads = JSON.parse(sessionStorage.getItem(RELOAD_KEY) ?? '{}');
        return Date.now() - (reloads[videoId()] ?? 0) < RELOAD_WINDOW_MS;
    };
    // An ad the script muted and sped up, to hear the video again at its own speed once the ad is over.
    let mutedAd = null;
    // ponytail: as fast as Chrome plays at most. Ladybird would go up to 64, which no usual browser does.
    const AD_PLAYBACK_RATE = 16;
    const reloadAfterBlock = () => {
        const url = new URL(location.href);
        const id = videoId();
        const reloads = JSON.parse(sessionStorage.getItem(RELOAD_KEY) ?? '{}');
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
                mutedAd.video.muted = mutedAd.muted;
                mutedAd.video.playbackRate = mutedAd.playbackRate;
                mutedAd = null;
            }
            const main = document.querySelector('.html5-main-video');
            if (main && main.currentTime > 0)
                lastVideo = { id: videoId(), time: main.currentTime };
            return;
        }
        const video = player.querySelector('video');
        // YouTube can take the seek below for an ad blocker and block the video. After it did that once, the ads of
        // the reloaded video play out muted and 16 times as fast, skipped as soon as they let.
        if (video && wasReloadedAfterBlock()) {
            if (!mutedAd)
                mutedAd = { video, muted: video.muted, playbackRate: video.playbackRate };
            video.muted = true;
            if (video.playbackRate !== AD_PLAYBACK_RATE)
                video.playbackRate = AD_PLAYBACK_RATE;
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
