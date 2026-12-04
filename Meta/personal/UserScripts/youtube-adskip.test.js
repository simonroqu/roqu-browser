// Run: node Meta/personal/UserScripts/youtube-adskip.test.js Meta/personal/UserScripts/youtube-adskip.user.js
// Offline check of youtube-adskip.user.js with a stub page. No network.
// SPDX-License-Identifier: GPL-3.0-or-later
const fs = require('fs');
const assert = require('assert');
const source = fs.readFileSync(process.argv[2], 'utf8');

function page(href, { player = null } = {}) {
    const state = { ad: null, skip: null, popup: null };
    const adPlayer = {
        classList: { contains: () => false },
        querySelector: selector => selector === '.ytp-skip-ad-button' ? state.skip : null,
    };
    const observers = [];
    const document = {
        readyState: 'complete',
        addEventListener() {},
        getElementById: id => id === 'movie_player' ? player : null,
        querySelector(selector) {
            if (selector === '.html5-video-player.ad-showing') return state.ad ? adPlayer : null;
            if (selector === 'ytd-watch-flexy[player-unavailable]') return state.unavailable;
            if (selector === '.html5-main-video') return state.video;
            if (selector === 'ytd-watch-flexy yt-playability-error-supported-renderers') return state.errorScreen;
            return null;
        },
    };
    class MutationObserver {
        constructor(callback) { observers.push(callback); }
        observe() {}
    }
    const timeouts = [];
    // The page's own globals, which the script hooks; copies, so the test's own stay untouched.
    const window = {
        JSON: { parse: JSON.parse, stringify: JSON.stringify },
        fetch: async (url, init) => window.fetchAnswer(url, init),
        fetchAnswer: () => new Response('{}'),
        Request: class {},
        Node: class { appendChild(child) { return child; } },
        setTimeout: (fn, ms) => { timeouts.push([fn, ms]); return timeouts.length; },
        Map: class extends Map {},
        Array: class extends Array {},
        Promise: class extends Promise {},
        ladybirdTrustedClick: element => clicks.push(element),
    };
    const clicks = [];
    let tick;
    const location = { href, search: new URL(href).search, startsWith: undefined };
    new Function('window', 'document', 'location', 'setInterval', 'Response', 'MutationObserver', source)(
        window, document, location, fn => { tick = fn; }, Response, MutationObserver);
    const runTimeouts = () => { while (timeouts.length) timeouts.shift()[0](); };
    return { window, state, clicks, tick: () => tick(), timeouts, runTimeouts, observers, location };
}

(async () => {
    // The player's requests are edited by the token in the user agent, and only requests with one.
    let p = page('https://www.youtube.com/watch?v=abc');
    const request = token => ({
        attestationRequest: {},
        context: { client: { clientName: 'WEB', userAgent: `Mozilla/5.0 (X11; Linux x86_64${token ? '; ' + token : ''}) Ladybird` } },
        playbackContext: { contentPlaybackContext: { referer: 'https://www.youtube.com/watch?v=abc' } },
    });
    const channel = JSON.parse(p.window.JSON.stringify(request('channel')));
    assert.strictEqual(channel.context.client.clientScreen, 'CHANNEL');
    assert.strictEqual(channel.playbackContext.contentPlaybackContext.referer, 'https://www.youtube.com/watch?v=abc#reloadxhr');
    assert.strictEqual(JSON.parse(p.window.JSON.stringify(request('oaeb'))).params, 'oAEBogYBLg');
    assert.strictEqual(JSON.parse(p.window.JSON.stringify(request('eafg'))).params, 'eAFgAQ');
    assert.deepStrictEqual(JSON.parse(p.window.JSON.stringify(request(''))), request(''));
    const comment = { createCommentParams: 'x', context: { client: { userAgent: 'Mozilla/5.0 (X11; Linux; oaeb) Ladybird' } } };
    assert.strictEqual(JSON.parse(p.window.JSON.stringify(comment)).context.client.userAgent, 'Mozilla/5.0 (X11; Linux) Ladybird');

    // The first page's player data has no ads, the rest of it stays.
    p.window.ytInitialPlayerResponse = { videoDetails: { videoId: 'abc' }, adPlacements: [1], playerAds: [2], adSlots: [3] };
    assert.deepStrictEqual(JSON.parse(JSON.stringify(p.window.ytInitialPlayerResponse)), { videoDetails: { videoId: 'abc' } });
    assert.strictEqual(p.window.ytInitialPlayerResponse.adPlacements, undefined);

    // Fetched player data names its ads "no_ads", other fetches stay as they are.
    p.window.fetchAnswer = () => new Response('{"adPlacements":[1],"adSlots":[2]}', { status: 200 });
    assert.strictEqual(await (await p.window.fetch('https://www.youtube.com/youtubei/v1/player?prettyPrint=false')).text(), '{"no_ads":[1],"no_ads":[2]}');
    assert.strictEqual(await (await p.window.fetch('https://www.youtube.com/youtubei/v1/next?x')).text(), '{"adPlacements":[1],"adSlots":[2]}');

    // The block's 17 s wait with a native callback takes 17 ms; other timers keep their time.
    const before = p.timeouts.length;
    p.window.setTimeout(Math.max, 17000);
    p.window.setTimeout(() => {}, 17000);
    assert.deepStrictEqual(p.timeouts.slice(before).map(([, ms]) => ms), [17, 17000]);

    // An inline script holding on to window.fetch is emptied before it runs, also when its text comes in pieces.
    const script = text => ({ nodeName: 'SCRIPT', src: '', text, set textContent(value) { this.text = value; } });
    const fetchHolder = script('a(window,"fetch")');
    const other = script('ytcfg.set({})');
    p.observers[0]([{ type: 'childList', addedNodes: [fetchHolder, other] }]);
    const late = script('a(window,"fetch")');
    p.observers[0]([{ type: 'characterData', target: { nodeName: '#text', parentNode: late } }]);
    assert.deepStrictEqual([fetchHolder.text, other.text, late.text], ['', 'ytcfg.set({})', '']);

    // Blocked for an ad blocker: the video is loaded again in the player, with the next token in the user agent.
    const loads = [];
    const player = {
        getPlayerResponse: () => ({
            videoDetails: { videoId: 'abc' },
            playabilityStatus: {
                status: 'UNPLAYABLE',
                errorScreen: { playerErrorMessageRenderer: { subreason: { runs: [{ navigationEndpoint: { commandMetadata: { webCommandMetadata: { webPageType: 'WEB_PAGE_TYPE_UNKNOWN', url: 'https://support.google.com/youtube/answer/3037019' } } } }] } } },
            },
        }),
        getStatsForNerds: () => ({ debug_info: '' }),
        getProgressState: () => ({ duration: 100, loaded: 0, current: 0 }),
        getPlayerStateObject: () => ({ isBuffering: false }),
        loadVideoById: (id, start) => loads.push([id, start]),
    };
    p = page('https://www.youtube.com/watch?v=abc', { player });
    p.window.ytcfg = { data_: { INNERTUBE_CONTEXT: { client: { userAgent: 'Mozilla/5.0 (X11; Linux x86_64) Ladybird' } } } };
    p.runTimeouts();
    assert.deepStrictEqual(loads, [['abc', 0]]);
    assert.strictEqual(p.window.ytcfg.data_.INNERTUBE_CONTEXT.client.userAgent, 'Mozilla/5.0 (X11; Linux x86_64; oaeb) Ladybird');
    // Still blocked: the last token; then the user agent goes back to the browser's own.
    p.observers.at(-1)();
    assert.strictEqual(p.window.ytcfg.data_.INNERTUBE_CONTEXT.client.userAgent, 'Mozilla/5.0 (X11; Linux x86_64; eafg) Ladybird');
    p.observers.at(-1)();
    assert.strictEqual(p.window.ytcfg.data_.INNERTUBE_CONTEXT.client.userAgent, 'Mozilla/5.0 (X11; Linux x86_64) Ladybird');
    assert.strictEqual(loads.length, 3);
    // Every token tried: no more loads, however often the page changes.
    p.observers.at(-1)();
    p.observers.at(-1)();
    assert.strictEqual(loads.length, 3);
    // Another video in the same tab gets its own tries.
    const blocked = player.getPlayerResponse();
    player.getPlayerResponse = () => ({ ...blocked, videoDetails: { videoId: 'xyz' } });
    p.observers.at(-1)();
    assert.deepStrictEqual(loads.at(-1), ['xyz', 0]);

    // The newer block (status ERROR, enforcement screen, no duration, no videoDetails): the same reloads, one per blocked
    // response, the video id from the URL.
    loads.length = 0;
    const enforcement = () => ({ playabilityStatus: { status: 'ERROR', errorScreen: { enforcementMessageViewModel: {} } } });
    let current = enforcement();
    const errorPlayer = { ...player, getPlayerResponse: () => current, getProgressState: () => ({ duration: 0, loaded: 0, current: 0 }) };
    p = page('https://www.youtube.com/watch?v=abc&t=7', { player: errorPlayer });
    p.window.ytcfg = { data_: { INNERTUBE_CONTEXT: { client: { userAgent: 'Mozilla/5.0 (X11; Linux x86_64) Ladybird' } } } };
    p.runTimeouts();
    p.observers.at(-1)();
    assert.deepStrictEqual(loads, [['abc', 7]]);
    assert.strictEqual(p.window.ytcfg.data_.INNERTUBE_CONTEXT.client.userAgent, 'Mozilla/5.0 (X11; Linux x86_64; oaeb) Ladybird');
    for (let i = 0; i < 4; ++i) {
        current = enforcement();
        p.observers.at(-1)();
    }
    assert.strictEqual(loads.length, 3);
    assert.strictEqual(p.window.ytcfg.data_.INNERTUBE_CONTEXT.client.userAgent, 'Mozilla/5.0 (X11; Linux x86_64) Ladybird');

    // A page that kept the player hidden after a block shows it again once the video plays, not before.
    const flexy = { attributes: new Set(['player-unavailable']), removeAttribute(name) { this.attributes.delete(name); } };
    p.state.unavailable = flexy;
    p.state.video = { paused: true, readyState: 4 };
    p.tick();
    assert(flexy.attributes.has('player-unavailable'));
    p.state.video.paused = false;
    p.tick();
    assert(!flexy.attributes.has('player-unavailable'));
    // Its error screen is hidden while the video is playable, and back with its own display once it isn't.
    p.state.errorScreen = { style: { display: 'block' } };
    current = { playabilityStatus: { status: 'OK' } };
    p.tick();
    assert.strictEqual(p.state.errorScreen.style.display, 'none');
    current = enforcement();
    p.tick();
    assert.strictEqual(p.state.errorScreen.style.display, 'block');

    // A premium account is left alone.
    p = page('https://www.youtube.com/watch?v=abc', { player });
    p.window.ytInitialData = { topbar: { desktopTopbarRenderer: { logo: { topbarLogoRenderer: { iconImage: { iconType: 'YOUTUBE_PREMIUM_LOGO' } } } } } };
    p.window.ytcfg = { data_: { INNERTUBE_CONTEXT: { client: { userAgent: 'UA' } } } };
    loads.length = 0;
    p.runTimeouts();
    assert.deepStrictEqual(loads, []);

    // An ad that still comes is never touched; its skip button is clicked once it shows.
    p = page('https://www.youtube.com/watch?v=abc');
    p.state.ad = { currentTime: 0.5, muted: false, playbackRate: 1 };
    p.tick();
    assert.deepStrictEqual(p.clicks, []);
    p.state.skip = { offsetParent: {} };
    p.tick();
    assert.deepStrictEqual(p.clicks, [p.state.skip]);
    assert.deepStrictEqual(p.state.ad, { currentTime: 0.5, muted: false, playbackRate: 1 });

    console.log('all adskip checks passed');
})().catch(error => { console.error(error); process.exit(1); });
