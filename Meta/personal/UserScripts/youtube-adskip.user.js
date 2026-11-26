// ==UserScript==
// @name         YouTube Ad Skip
// @match        *://*.youtube.com/*
// @run-at       document-start
// @grant        none
// ==/UserScript==
// ponytail: polling every 250 ms, MutationObserver if it ever costs anything noticeable
setInterval(() => {
    const video = document.querySelector('.html5-video-player.ad-showing video');
    if (video && isFinite(video.duration) && video.currentTime < video.duration)
        video.currentTime = video.duration;
    document.querySelector('.ytp-skip-ad-button, .ytp-ad-skip-button, .ytp-ad-skip-button-modern')?.click();
}, 250);
