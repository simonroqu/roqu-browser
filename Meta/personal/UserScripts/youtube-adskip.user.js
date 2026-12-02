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
    // ponytail: polling every 250 ms, MutationObserver if it ever costs anything noticeable
    setInterval(() => {
        // Anti-adblock popup ("Werbeblocker sind auf YouTube nicht erlaubt", close button only works after a while)
        // and the "YouTube Premium" upsell popups: they pause the video. Remove them with their backdrop and play on.
        const popup = document.querySelector(
            'ytd-enforcement-message-view-model, yt-upsell-dialog-renderer, ytd-mealbar-promo-renderer, yt-mealbar-promo-renderer');
        if (popup) {
            (popup.closest('tp-yt-paper-dialog') ?? popup).remove();
            document.querySelector('tp-yt-iron-overlay-backdrop')?.remove();
            document.querySelector('.html5-main-video')?.play();
        }
        const player = document.querySelector('.html5-video-player.ad-showing');
        if (!player)
            return;
        const video = player.querySelector('video');
        // Seek to just before the end and let it play out: a seek straight to the end can leave it paused at the
        // last frame without "ended" (stuck at 0:06 / 0:06, play icon), so YouTube never moves on.
        if (video && isFinite(video.duration)) {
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
