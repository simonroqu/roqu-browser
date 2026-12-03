// Run: node Meta/personal/UserScripts/youtube-adskip.test.js Meta/personal/UserScripts/youtube-adskip.user.js
// Offline check of the reload-after-block logic of youtube-adskip.user.js, with a stub page. No network.
const fs = require('fs');
const assert = require('assert');
const source = fs.readFileSync(process.argv[2], 'utf8');

const storage = new Map();
const sessionStorage = { getItem: k => storage.has(k) ? storage.get(k) : null, setItem: (k, v) => storage.set(k, String(v)) };

function page(href, { time = 0, blocked = false } = {}) {
    const replaced = [];
    const removed = [];
    const main = { currentTime: time, play() {} };
    const enforcement = { tagName: 'YTD-ENFORCEMENT-MESSAGE-VIEW-MODEL', closest: () => null, remove() { removed.push('enforcement'); state.blocked = false; } };
    const state = { blocked, ad: null };
    const player = { classList: { contains: () => false }, querySelector: selector => selector === 'video' ? state.ad : null };
    const document = {
        querySelector(selector) {
            if (selector === '.html5-main-video') return main;
            if (selector.startsWith('ytd-enforcement-message-view-model')) return state.blocked ? enforcement : null;
            if (selector === '.html5-video-player.ad-showing') return state.ad ? player : null;
            return null;
        },
    };
    let tick;
    const location = { href, replace: url => replaced.push(url) };
    new Function('window', 'document', 'location', 'sessionStorage', 'setInterval', source)(
        {}, document, location, sessionStorage, fn => { tick = fn; });
    return { tick: () => tick(), replaced, removed, state, main, location };
}

// The video plays at 42 s, then YouTube blocks it: one reload, at 42 s.
let p = page('https://www.youtube.com/watch?v=abc', { time: 42.7 });
p.tick();
p.state.blocked = true;
p.tick();
assert.deepStrictEqual(p.replaced, ['https://www.youtube.com/watch?v=abc&t=42s']);
assert.deepStrictEqual(p.removed, []);

// After that reload YouTube blocks again: no second reload, the popup is removed instead.
p = page('https://www.youtube.com/watch?v=abc&t=42s', { blocked: true });
p.tick();
assert.deepStrictEqual(p.replaced, []);
assert.deepStrictEqual(p.removed, ['enforcement']);

// Another video may still reload once, from its start (no time of its own yet).
p = page('https://www.youtube.com/watch?v=xyz', { blocked: true });
p.tick();
assert.deepStrictEqual(p.replaced, ['https://www.youtube.com/watch?v=xyz']);

// A time remembered for one video is not used for another one opened in the same page.
p = page('https://www.youtube.com/watch?v=one', { time: 90 });
p.tick();
p.location.href = 'https://www.youtube.com/watch?v=two';
p.main.currentTime = 0;
p.state.blocked = true;
p.tick();
assert.deepStrictEqual(p.replaced, ['https://www.youtube.com/watch?v=two']);

// After a block and its reload, an ad is not seeked (that is what YouTube blocks for), only muted, and the video is
// heard again once the ad is over.
p = page('https://www.youtube.com/watch?v=abc&t=42s');
p.state.ad = { currentTime: 0.5, duration: 10, muted: false, paused: false, playbackRate: 1.25, play() {} };
p.tick();
assert.strictEqual(p.state.ad.currentTime, 0.5);
assert.strictEqual(p.state.ad.muted, true);
assert.strictEqual(p.state.ad.playbackRate, 16);
// YouTube may set the rate back while the ad runs; it goes to 16 again, and what was before is still restored.
p.state.ad.playbackRate = 1;
p.tick();
assert.strictEqual(p.state.ad.playbackRate, 16);
const ad = p.state.ad;
p.state.ad = null;
p.tick();
assert.strictEqual(ad.muted, false);
assert.strictEqual(ad.playbackRate, 1.25);

// Without a block before, an ad is seeked to its end as before.
p = page('https://www.youtube.com/watch?v=fresh');
p.state.ad = { currentTime: 0.5, duration: 10, muted: false, paused: false, playbackRate: 1, play() {} };
p.tick();
assert.strictEqual(p.state.ad.currentTime, 9.9);
assert.strictEqual(p.state.ad.muted, false);
assert.strictEqual(p.state.ad.playbackRate, 1);

console.log('all adskip reload checks passed');
