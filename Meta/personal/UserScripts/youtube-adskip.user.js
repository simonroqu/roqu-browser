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
