// ==UserScript==
// @name         YouTube Ad Skip
// @match        *://*.youtube.com/*
// @run-at       document-start
// @grant        none
// ==/UserScript==
//
// SPDX-License-Identifier: GPL-3.0-or-later
// The part marked "uBO" is ported from the YouTube rules of uBlock Origin's filter lists (uBlockOrigin/uAssets,
// filters/quick-fixes.txt and filters/filters.txt, as of 2026-12-03), which are under the GPL-3.0. So this file is too.
(() => {
    // ---- uBO ------------------------------------------------------------------------------------------------------
    // YouTube blocks a video ("Ad blockers are not allowed", UNPLAYABLE) once it notices ads that went missing. uBO
    // removes the ads anyway, and when the block comes, loads the video again in the player, with a request that YouTube
    // answers without one: a token in the client's user agent picks how (CHANNEL screen, or one of two "params"), and
    // the request is edited accordingly as it is serialized. Each try that fails moves on to the next.

    // set: ytInitialPlayerResponse.{playerAds,adPlacements,adSlots} and playerResponse.adPlacements read as undefined.
    const setUndefined = (root, path) => {
        const [first, ...rest] = path;
        let value = root[first];
        Object.defineProperty(root, first, {
            configurable: true,
            get: () => value,
            set: newValue => {
                value = newValue;
                if (value && typeof value === 'object')
                    for (const key of rest)
                        Object.defineProperty(value, key, { configurable: true, get: () => undefined, set: () => {} });
            },
        });
        if (value !== undefined)
            root[first] = value;
    };
    setUndefined(window, ['ytInitialPlayerResponse', 'playerAds', 'adPlacements', 'adSlots']);
    setUndefined(window, ['playerResponse', 'adPlacements']);

    // trusted-rpfr: in the player's fetched data, "adPlacements" and "adSlots" become "no_ads".
    window.fetch = new Proxy(window.fetch, {
        apply: async (target, self, args) => {
            const response = await Reflect.apply(target, self, args);
            const url = typeof args[0] === 'string' ? args[0] : args[0]?.url ?? '';
            if (!/player\?|\/get_watch\?/.test(url))
                return response;
            const text = (await response.clone().text()).replaceAll('"adPlacements"', '"no_ads"').replaceAll('"adSlots"', '"no_ads"');
            const edited = new Response(text, { status: response.status, statusText: response.statusText, headers: response.headers });
            // A new response knows nothing of the request it answers, which a page could check.
            Object.defineProperties(edited, {
                ok: { value: response.ok },
                redirected: { value: response.redirected },
                type: { value: response.type },
                url: { value: response.url },
            });
            return edited;
        },
    });
    // trusted-prevent-dom-bypass: a frame appended to the page doesn't hand out an untouched fetch or Request.
    window.Node.prototype.appendChild = new Proxy(window.Node.prototype.appendChild, {
        apply: (target, self, args) => {
            const result = Reflect.apply(target, self, args);
            const frameWindow = args[0]?.contentWindow;
            if (frameWindow) {
                try {
                    frameWindow.fetch = window.fetch;
                    frameWindow.Request = window.Request;
                } catch {}
            }
            return result;
        },
    });

    // rmnt, script, 'window,"fetch"': YouTube's inline script that holds on to fetch (and so sees ours) is emptied
    // before it runs. characterData too: the parser can add a script's text in pieces.
    new MutationObserver(records => {
        for (const record of records) {
            for (const node of record.type === 'characterData' ? [record.target] : record.addedNodes) {
                const script = node.nodeName === 'SCRIPT' ? node : node.parentNode?.nodeName === 'SCRIPT' ? node.parentNode : null;
                if (script && !script.src && script.text.includes('window,"fetch"'))
                    script.textContent = '';
            }
        }
    }).observe(document, { childList: true, characterData: true, subtree: true });

    // trusted-edit-inbound-object, JSON.stringify: the player's requests, edited by the token in the user agent.
    const RELOAD_TOKENS = /channel|oaeb|eafg|yaf4/;
    const editRequest = request => {
        if (!request || typeof request !== 'object')
            return;
        const client = request.context?.client;
        const userAgent = client?.userAgent ?? '';
        if ('attestationRequest' in request) {
            if (userAgent.includes('channel') && client.clientName === 'WEB')
                client.clientScreen = 'CHANNEL';
            if (userAgent.includes('oaeb'))
                request.params = 'oAEBogYBLg';
            if (userAgent.includes('eafg'))
                request.params = 'eAFgAQ';
        }
        if ('serializedThirdPartyEmbedConfig' in request) {
            if (userAgent.includes('channel') && client.clientName === 'WEB_EMBEDDED_PLAYER')
                client.clientScreen = 'CHANNEL';
            if (userAgent.includes('eafg'))
                request.params = 'eAFgAQ';
        }
        const isReload = ('attestationRequest' in request && RELOAD_TOKENS.test(userAgent))
            || (request.context?.thirdParty?.embeddedPlayerContext && /channel|eafg|yaf4/.test(userAgent));
        const playback = request.playbackContext?.contentPlaybackContext;
        if (isReload && playback && typeof playback.referer === 'string')
            playback.referer = playback.referer.replace(/(?:#reloadxhr)?$/, '#reloadxhr');
        // Comments are posted without the token.
        if ('createCommentParams' in request && client)
            client.userAgent = userAgent.replace(/; (channel|oaeb|eafg|yaf4)\b/, '');
    };
    window.JSON.stringify = new Proxy(window.JSON.stringify, {
        apply: (target, self, args) => {
            editRequest(args[0]);
            return Reflect.apply(target, self, args);
        },
    });

    // nano-stb: a 17 s wait the block makes with a native callback takes 17 ms.
    window.setTimeout = new Proxy(window.setTimeout, {
        apply: (target, self, args) => {
            if (args[1] === 17000 && String(args[0]).includes('[native code]'))
                args[1] = 17;
            return Reflect.apply(target, self, args);
        },
    });

    // rpnt (serverContract): the reload in the player, as uBO has it but for line breaks, names and one limit (marked),
    // and run once ytcfg has the client, instead of from inside YouTube's own script.
    const onDomReady = callback => {
        if (document.readyState === 'loading')
            document.addEventListener('DOMContentLoaded', callback);
        else
            callback();
    };
    const startReloads = () => {
        if ("YOUTUBE_PREMIUM_LOGO" === window.ytInitialData?.topbar?.desktopTopbarRenderer?.logo?.topbarLogoRenderer?.iconImage?.iconType
            || "YOUTUBE_PREMIUM_LOGO" === document.getElementById("masthead")?.attributes?.["logo-type"]?.value
            || location.href.startsWith("https://www.youtube.com/tv#/"))
            return;
        const userAgent = window.ytcfg.data_.INNERTUBE_CONTEXT.client.userAgent;
        const tokens = location.href.startsWith("https://www.youtube.com/embed/") ? ["channel", "eafg"] : ["channel", "oaeb", "eafg"];
        let stalled = false;
        let remaining = tokens;
        // personal: the video the tries were for, so that each video gets its own.
        let triedVideo = null;
        let handledBlock = null;
        const setToken = token => {
            if (token) {
                const browser = userAgent?.match?.(/Mozilla\/5\.0 \([^)]+/)?.[0];
                window.ytcfg.data_.INNERTUBE_CONTEXT.client.userAgent = browser ? userAgent.replace?.(browser, browser + "; " + token) : userAgent;
            } else {
                window.ytcfg.data_.INNERTUBE_CONTEXT.client.userAgent = userAgent;
            }
        };
        const playerState = () => {
            const player = document.getElementById("movie_player");
            return {
                player,
                response: player?.getPlayerResponse?.(),
                stats: player?.getStatsForNerds?.(),
                progress: player?.getProgressState?.(),
                buffer: player?.getPlayerStateObject?.()?.isBuffering,
            };
        };
        const isStalled = (buffering, stats, left) => buffering && "0.00 s" === stats?.buffer_health_seconds && "0x0" === stats?.resolution && left.length > 0;
        const checkStall = () => {
            const { player, response, stats, buffer } = playerState();
            if (!stalled && player && isStalled(buffer, stats, remaining)) {
                if (response?.playbackTracking?.videostatsPlaybackUrl?.baseUrl?.includes?.("reloadxhr"))
                    remaining = remaining.slice(1);
                stalled = true;
            }
        };
        onDomReady(() => {
            const check = () => {
                const { player, response, stats, progress, buffer } = playerState();
                if (player && (location.href.includes("/watch?") || location.href.includes("/embed/"))) {
                    // personal: since 2026-12-04 YouTube also blocks with status ERROR and an enforcement error screen,
                    // which uBO doesn't catch yet. Such a response has no duration, so this comes before uBO's progress
                    // check. Same reload with the next token; each blocked response only once, since the observer runs
                    // again on every change of the page while the player still holds it.
                    if (response?.playabilityStatus?.errorScreen?.enforcementMessageViewModel) {
                        if (response === handledBlock)
                            return;
                        handledBlock = response;
                        const params = new URLSearchParams(location.search);
                        const videoId = response.videoDetails?.videoId ?? params.get("v") ?? location.pathname.split("/").pop();
                        if (videoId !== triedVideo) {
                            triedVideo = videoId;
                            remaining = tokens;
                        }
                        if (remaining.length === 0)
                            return;
                        remaining = remaining.slice(1);
                        remaining.length > 0 ? setToken(remaining[0]) : setToken("");
                        stalled = false;
                        player.loadVideoById(videoId, parseInt(params.get("t"), 10) || 0);
                        return;
                    }
                    if (progress && progress.duration > 0 && (progress.loaded < progress.duration || progress.duration - progress.current > 1) || response?.videoDetails?.isLive) {
                        if (stats && !stats?.debug_info?.startsWith?.("SSAP, AD")) {
                            const params = new URLSearchParams(location.search);
                            const videoId = response.videoDetails?.videoId;
                            if (videoId !== triedVideo) {
                                triedVideo = videoId;
                                if (remaining.length === 0)
                                    remaining = tokens;
                            }
                            const start = response.playerConfig?.playbackStartConfig?.startSeconds || parseInt(params.get("t"), 10) || 0;
                            const errorScreen = response.playabilityStatus?.errorScreen;
                            const reason = JSON.stringify(errorScreen?.playerErrorMessageRenderer?.subreason?.runs || errorScreen?.playerInterstitialRenderer?.content?.interstitialViewModel?.description?.commandRuns);
                            if ("UNPLAYABLE" === response?.playabilityStatus?.status && !errorScreen?.playerErrorMessageRenderer?.playerCaptchaViewModel
                                && reason?.includes?.("WEB_PAGE_TYPE_UNKNOWN") && reason?.includes?.("https://support.google.com/youtube/answer/3037019")) {
                                // Blocked for an ad blocker: the next token, and the video again.
                                // personal: not uBO's: once every token was tried, it gives up, rather than loading the
                                // video again at every change of the page, which would flood YouTube with requests.
                                if (remaining.length === 0)
                                    return;
                                remaining = remaining.slice(1);
                                remaining.length > 0 ? setToken(remaining[0]) : setToken("");
                                stalled = false;
                                player.loadVideoById(videoId, start);
                            } else if (0 === remaining.length) {
                                stalled = false;
                                setToken("");
                            } else if (isStalled(buffer, stats, remaining) && stalled) {
                                setToken(remaining[0]);
                                stalled = false;
                                player.loadVideoById(videoId, start);
                            } else if (!stalled && progress.current - start > .1 && progress.current - start < 5 && location.href.includes("&list=") && null === player.getPlaylistId?.()) {
                                const manager = document.querySelector("yt-playlist-manager");
                                const data = manager?.getPlaylistData?.();
                                if (data) {
                                    manager.setPlaylistData?.(data);
                                    manager.setPlayerPlaybackControlData?.({ playlistPanelRenderer: data });
                                }
                            }
                            return;
                        }
                        // An ad inserted into the stream on the server (SSAP) is seeked past.
                        if (stats && progress.duration > 0)
                            player.seekTo?.(progress.duration);
                    }
                } else {
                    remaining = tokens;
                }
            };
            check();
            new MutationObserver(() => check()).observe(document, { childList: true, subtree: true });
        });
        // A stalled player shows in these two of YouTube's internal calls.
        window.Map.prototype.has = new Proxy(window.Map.prototype.has, {
            apply: (target, self, args) => {
                if ("onSnackbarMessage" === args?.[0] && !stalled)
                    checkStall();
                return Reflect.apply(target, self, args);
            },
        });
        window.Array.prototype.push = new Proxy(window.Array.prototype.push, {
            apply: (target, self, args) => {
                const item = args?.[0];
                if (item && typeof item === "object" && item.constructor.name === "Uint8Array" && item.buffer?.byteLength === item.length && (item.length === 105 || item.length === 104))
                    checkStall();
                return Reflect.apply(target, self, args);
            },
        });
        // YouTube's reaction to an abnormality it detected is never run.
        window.Promise.prototype.then = new Proxy(window.Promise.prototype.then, {
            apply: (target, self, args) => {
                if (typeof args[0] === "function" && args[0].toString().includes("onAbnormalityDetected"))
                    args[0] = function () {};
                return Reflect.apply(target, self, args);
            },
        });
    };
    // ponytail: polls for ytcfg every 5 ms for up to 10 s; it is set by YouTube's first inline scripts.
    const waitForClient = (tries = 2000) => {
        if (window.ytcfg?.data_?.INNERTUBE_CONTEXT?.client)
            startReloads();
        else if (tries > 0)
            window.setTimeout(() => waitForClient(tries - 1), 5);
    };
    waitForClient();

    // ---- Ours -----------------------------------------------------------------------------------------------------
    // Ladybird only offers this to user scripts while they start; kept in this scope so the page cannot reach it.
    // YouTube ignores clicks that are not trusted, so the skip button needs a real one.
    const trustedClick = window.ladybirdTrustedClick ?? (element => element.click());
    let lastPlayPress = 0;
    // Error screens hidden below, with the display they had.
    const hiddenErrorScreens = new WeakMap();
    // ponytail: polling every 250 ms, MutationObserver if it ever costs anything noticeable
    setInterval(() => {
        // The anti-adblock popup (while the video reloads above) and the "YouTube Premium" upsell popups: they pause the
        // video. Remove them with their backdrop and play on.
        const popup = document.querySelector(
            'ytd-enforcement-message-view-model, yt-upsell-dialog-renderer, ytd-mealbar-promo-renderer, yt-mealbar-promo-renderer');
        if (popup) {
            (popup.closest('tp-yt-paper-dialog') ?? popup).remove();
            document.querySelector('tp-yt-iron-overlay-backdrop')?.remove();
            document.querySelector('.html5-main-video')?.play();
        }
        // After a block, the page keeps the player hidden behind its error screen, even once the reload above plays
        // (sound, no picture). Once the video really plays, show the player again (like uBO's commented-out rules for
        // the older block: ra player-unavailable).
        const unavailable = document.querySelector('ytd-watch-flexy[player-unavailable]');
        const video = document.querySelector('.html5-main-video');
        if (unavailable && video && !video.paused && video.readyState > 2)
            unavailable.removeAttribute('player-unavailable');
        // The error screen stays on top of the player too: hidden while YouTube says the video plays (status OK), and
        // given its own display back as soon as it doesn't, so a real error of a later video still shows.
        const errorScreen = document.querySelector('ytd-watch-flexy yt-playability-error-supported-renderers');
        if (errorScreen) {
            const playable = document.getElementById('movie_player')?.getPlayerResponse?.()?.playabilityStatus?.status === 'OK';
            if (playable && !hiddenErrorScreens.has(errorScreen)) {
                hiddenErrorScreens.set(errorScreen, errorScreen.style.display);
                errorScreen.style.display = 'none';
            } else if (!playable && hiddenErrorScreens.has(errorScreen)) {
                errorScreen.style.display = hiddenErrorScreens.get(errorScreen);
                hiddenErrorScreens.delete(errorScreen);
            }
        }
        const player = document.querySelector('.html5-video-player.ad-showing');
        if (!player)
            return;
        // ponytail: an ad that still comes is only skipped as a person would, once YouTube offers it. YouTube watches the
        // ad's video and blocks the video when it is seeked, sped up or muted (seen 2026-12-03).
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
