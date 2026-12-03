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
    const main = { currentTime: time, paused: true, readyState: 4, play() {} };
    const enforcement = { tagName: 'YTD-ENFORCEMENT-MESSAGE-VIEW-MODEL', closest: () => null, remove() { removed.push('enforcement'); state.blocked = false; } };
    const state = { blocked, ad: null };
    const player = { classList: { contains: () => false }, querySelector: selector => selector === 'video' ? state.ad : null };
    const document = {
        querySelector(selector) {
            if (selector === '.html5-main-video') return main;
            if (selector === '.ytp-play-button') return 'play-button';
            if (selector.startsWith('ytd-enforcement-message-view-model')) return state.blocked ? enforcement : null;
            if (selector === '.html5-video-player.ad-showing') return state.ad ? player : null;
            return null;
        },
    };
    let tick;
    const location = { href, replace: url => replaced.push(url) };
    // The page's own JSON and Response, which the script may hook.
    const pageJSON = { parse: JSON.parse, stringify: JSON.stringify };
    class Response { constructor(body) { this.body = body; } }
    Response.prototype.json = function () { return Promise.resolve(JSON.parse(this.body)); };
    const window = {};
    const clicks = [];
    window.ladybirdTrustedClick = element => clicks.push(element);
    new Function('window', 'document', 'location', 'sessionStorage', 'setInterval', 'JSON', 'Response', source)(
        window, document, location, sessionStorage, fn => { tick = fn; }, pageJSON, Response);
    return { tick: () => tick(), replaced, removed, state, main, location, window, pageJSON, Response, clicks };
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
p.state.ad = { currentTime: 0.5, duration: 10, muted: false, paused: false, play() {} };
p.tick();
assert.strictEqual(p.state.ad.currentTime, 0.5);
assert.strictEqual(p.state.ad.muted, true);
const ad = p.state.ad;
p.state.ad = null;
p.tick();
assert.strictEqual(ad.muted, false);

// Without a block before, an ad is seeked to its end as before.
p = page('https://www.youtube.com/watch?v=fresh');
p.state.ad = { currentTime: 0.5, duration: 10, muted: false, paused: false, play() {} };
p.tick();
assert.strictEqual(p.state.ad.currentTime, 9.9);
assert.strictEqual(p.state.ad.muted, false);

(async () => {
// A page in a tab without any block in the last 10 minutes doesn't touch YouTube's data at all.
const saved = new Map(storage);
storage.clear();
const fresh = page('https://www.youtube.com/watch?v=fresh2');
for (const [key, value] of saved)
    storage.set(key, value);
assert.strictEqual(fresh.pageJSON.parse, JSON.parse);
assert.ok(!('ytInitialPlayerResponse' in fresh.window));

// In a page opened after the block of "abc", abc's ads are removed from its player data, other videos keep theirs.
const after = page('https://www.youtube.com/watch?v=abc&t=42s');
const parsed = after.pageJSON.parse('{"videoDetails":{"videoId":"abc"},"adPlacements":[1],"playerAds":[2],"title":"x"}');
assert.deepStrictEqual(parsed, { videoDetails: { videoId: 'abc' }, title: 'x' });
const other = after.pageJSON.parse('{"playerResponse":{"videoDetails":{"videoId":"zzz"},"adPlacements":[1]}}');
assert.deepStrictEqual(other.playerResponse.adPlacements, [1]);
const fetched = await new after.Response('{"videoDetails":{"videoId":"abc"},"adSlots":[3]}').json();
assert.ok(!('adSlots' in fetched));
after.window.ytInitialPlayerResponse = { videoDetails: { videoId: 'abc' }, adPlacements: [1] };
assert.ok(!('adPlacements' in after.window.ytInitialPlayerResponse));

// It presses play once, as YouTube doesn't start a video without its ads, but not again after the video played.
after.tick();
assert.deepStrictEqual(after.clicks, ['play-button']);
after.tick();
assert.deepStrictEqual(after.clicks, ['play-button']);
const played = page('https://www.youtube.com/watch?v=abc');
played.main.paused = false;
played.tick();
played.main.paused = true;
played.tick();
assert.deepStrictEqual(played.clicks, []);

console.log('all adskip reload checks passed');
})();
