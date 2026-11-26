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
    // The end screen after an ad ("Überspringen") counts down for seconds, so press any skip button in an ad player.
    // A full pointer sequence, since YouTube may listen for pointer or mouse events rather than click.
    const skip = document.querySelector('.html5-video-player.ad-showing :is(button[class*="skip"], [class*="skip"] button)');
    if (skip)
        for (const type of ['pointerdown', 'mousedown', 'pointerup', 'mouseup', 'click'])
            skip.dispatchEvent(new (type.startsWith('pointer') ? PointerEvent : MouseEvent)(type, { bubbles: true, cancelable: true, view: window }));
}, 250);
