// ==UserScript==
// @name        Cookie banners
// @match       *://*/*
// ==/UserScript==

// Roqu Browser answers cookie banners by itself. The browser loads this script into every page and frame when
// "Cookie banners" is on in Settings → Content blocking, and fills in the mode: "reject" rejects, or else saves
// the default (only necessary) choice; only a banner with no other way out (pay-or-accept walls) is accepted.
// "accept" accepts everything right away.
(() => {
    "use strict";

    const ACCEPT_ALL = "ROQU_COOKIE_MODE" === "accept";

    // Stop looking after this long, so pages without a banner don't keep us busy.
    const SCAN_DURATION_MS = 30000;
    const SCAN_INTERVAL_MS = 400;
    // After opening a banner's settings, wait this long for a reject/save button before accepting.
    const SETTINGS_WAIT_MS = 1500;

    // [reject, accept] selectors of common consent platforms. They're tried before the generic text search.
    const KNOWN_PLATFORMS = [
        ["#onetrust-reject-all-handler, .ot-pc-refuse-all-handler", "#onetrust-accept-btn-handler"],
        ["#CybotCookiebotDialogBodyButtonDecline", "#CybotCookiebotDialogBodyLevelButtonLevelOptinAllowAll, #CybotCookiebotDialogBodyButtonAccept"],
        ['[data-testid="uc-deny-all-button"]', '[data-testid="uc-accept-all-button"]'],
        ["#didomi-notice-disagree-button, .didomi-continue-without-agreeing", "#didomi-notice-agree-button"],
        [".sp_choice_type_13", ".sp_choice_type_11"],
        [".cmpboxbtnno", ".cmpboxbtnyes"],
        ['.qc-cmp2-summary-buttons button[mode="secondary"]', '.qc-cmp2-summary-buttons button[mode="primary"]'],
        [".cky-btn-reject", ".cky-btn-accept"],
        [".cmplz-deny", ".cmplz-accept"],
        [".cm-btn-decline", ".cm-btn-accept-all"],
        ["[data-cookie-refuse], ._brlbs-refuse-btn", "[data-cookie-accept-all]"],
        ["#truste-consent-required", "#truste-consent-button"],
        [".fc-cta-do-not-consent", ".fc-cta-consent"],
        ["#W0wltc", "#L2AGLb"],
    ];

    // Button texts, after normalize(): lower case, letters, digits and "&" only.
    const REJECT = [
        /^(alle[sn]? )?(optionalen? |nicht notwendigen? )?(cookies )?(ablehnen|verweigern|zurückweisen)( (und|&) (schließen|weiter|fortfahren))?$/,
        /^(nur|lediglich) (technisch |unbedingt |funktional )?(notwendigen?|erforderlichen?|essenziellen?|essentiellen?|nötigen?)( cookies)?( (akzeptieren|zulassen|erlauben|verwenden|speichern))?$/,
        /^(nicht einverstanden|nicht zustimmen|nein danke|nein)$/,
        /^(weiter|fortfahren) ohne (cookies|zustimmung|einwilligung|akzeptieren|zuzustimmen)$/,
        /^(i )?(reject|decline|deny|refuse|disagree)( all)?( cookies)?( (and|&) close)?$/,
        /^(use |allow |accept )?(only )?(strictly )?(necessary|essential|required)( cookies)?( only)?$/,
        /^(continue|proceed) without (accepting|agreeing|consent|consenting)$/,
        /^(do not|don t|dont) (accept|agree|consent)$/,
        /^(no thanks|no)$/,
        /^(tout )?refuser( tout)?$/,
        /^continuer sans accepter$/,
        /^(rifiuta|rechazar|weigeren)( tutto| todo| alles)?$/,
    ];
    const SAVE = [
        /^((meine )?(auswahl|einstellungen|präferenzen) )?(speichern|bestätigen|übernehmen)( (und|&) (schließen|weiter|beenden))?$/,
        /^(save|confirm)( my)?( choices| preferences| settings| selection)?( (and|&) (close|exit|continue))?$/,
        /^(enregistrer|confirmer)( mes choix)?$/,
    ];
    const SETTINGS = [
        /^((cookie )?einstellungen|(cookies )?anpassen|optionen|(mehr|weitere) optionen|details|einstellungen (verwalten|anpassen)|(individuelle )?datenschutzeinstellungen|zwecke anzeigen)$/,
        /^((cookie |privacy )?settings|(manage|customi[sz]e|set)( cookies| preferences| options| settings| my preferences| choices)?|more options|options|(cookie )?preferences)$/,
        /^(paramétrer|personnaliser|gérer mes choix)$/,
    ];
    const ACCEPT = [
        /^(alle[s]? )?(cookies )?(akzeptieren|zulassen|erlauben|annehmen)( (und|&) (schließen|weiter|fortfahren))?$/,
        /^(zustimmen|einverstanden|ich stimme zu|ich bin einverstanden|einwilligen|verstanden|alles klar|ok|okay)( (und|&) weiter)?$/,
        /^((i )?accept|(i )?agree|allow|got it|ok|okay)( all)?( cookies)?( (and|&) (close|continue))?$/,
        /^allow all( cookies)?$/,
        /^(tout )?accepter( (et|&) (fermer|continuer))?( tout)?$/,
        /^(accetta|aceptar|accepteren)( tutto| todo| alles)?$/,
    ];

    // Only buttons inside something that looks like a consent dialog are clicked.
    const CONSENT_ATTRIBUTE = /cookie|consent|gdpr|dsgvo|cmp|privacy|usercentrics|onetrust|didomi|notice/i;
    const CONSENT_TEXT = /cookie|consent|datenschutz|privacy|einwilligung|zustimmung|tracking|partner|vie privée/i;
    const CLICKABLE = 'button, a, [role="button"], input[type="button"], input[type="submit"]';

    let settingsClickedAt = 0;
    let done = false;
    const startedAt = Date.now();

    function normalize(text) {
        return (text || "")
            .toLowerCase()
            .replace(/[^\p{L}\p{N}&]+/gu, " ")
            .trim();
    }

    function labelOf(element) {
        const text = element instanceof HTMLInputElement ? element.value : element.textContent;
        return normalize(text || element.getAttribute("aria-label") || element.getAttribute("title"));
    }

    function isVisible(element) {
        if (!element.isConnected) return false;
        const rect = element.getBoundingClientRect();
        if (rect.width < 1 || rect.height < 1) return false;
        const style = getComputedStyle(element);
        return style.visibility !== "hidden" && style.display !== "none";
    }

    // A link that goes to another page (a privacy policy, a subscription offer) is never clicked.
    function staysOnPage(element) {
        if (!(element instanceof HTMLAnchorElement)) return true;
        const href = element.getAttribute("href");
        if (!href || href.startsWith("#") || href.startsWith("javascript:")) return true;
        return element.href.split("#")[0] === location.href.split("#")[0];
    }

    function isInConsentUI(element) {
        for (let node = element, depth = 0; node && depth < 20; depth++) {
            if (node instanceof Element) {
                const attributes = `${node.id} ${node.getAttribute("class") || ""} ${node.getAttribute("aria-label") || ""}`;
                if (CONSENT_ATTRIBUTE.test(attributes)) return true;
                const isOverlay =
                    node.getAttribute("role") === "dialog" ||
                    node.getAttribute("aria-modal") === "true" ||
                    ["fixed", "sticky"].includes(getComputedStyle(node).position);
                if (isOverlay && CONSENT_TEXT.test(node.textContent.slice(0, 5000))) return true;
            }
            node = node.parentNode || node.host;
        }
        // A frame of its own that talks about cookies is a consent dialog (e.g. Sourcepoint's message frames).
        return window !== window.top && CONSENT_TEXT.test(document.body?.textContent.slice(0, 5000) || "");
    }

    // ponytail: walks every element for open shadow roots (Usercentrics); fine at SCAN_INTERVAL_MS for SCAN_DURATION_MS.
    function queryAll(selector, root = document) {
        const found = [...root.querySelectorAll(selector)];
        for (const element of root.querySelectorAll("*")) {
            if (element.shadowRoot) found.push(...queryAll(selector, element.shadowRoot));
        }
        return found;
    }

    function firstClickable(elements, inConsentUI) {
        return elements.find(element => staysOnPage(element) && isVisible(element) && (!inConsentUI || isInConsentUI(element)));
    }

    function clickKnown(index) {
        return firstClickable(queryAll(KNOWN_PLATFORMS.map(platform => platform[index]).join(", ")), false);
    }

    function clickByText(buttons, patterns) {
        return firstClickable(
            buttons.filter(button => patterns.some(pattern => pattern.test(button.label))).map(button => button.element),
            true
        );
    }

    // Returns the element to click, and whether that click ends the work on this page.
    function choose() {
        const buttons = queryAll(CLICKABLE)
            .map(element => ({ element, label: labelOf(element) }))
            .filter(button => button.label.length > 0 && button.label.length < 60);

        if (ACCEPT_ALL) return [clickKnown(1) || clickByText(buttons, ACCEPT), true];

        const minimal = clickKnown(0) || clickByText(buttons, REJECT) || clickByText(buttons, SAVE);
        if (minimal) return [minimal, true];

        if (!settingsClickedAt) {
            const settings = clickByText(buttons, SETTINGS);
            if (settings) {
                settingsClickedAt = Date.now();
                return [settings, false];
            }
        } else if (Date.now() - settingsClickedAt < SETTINGS_WAIT_MS) {
            return [null, false];
        }

        // No way to say no: accept, so the page can be used.
        return [clickKnown(1) || clickByText(buttons, ACCEPT), true];
    }

    let timer = null;
    const observer = new MutationObserver(scheduleScan);
    const interval = setInterval(scheduleScan, 1000);

    function stop() {
        done = true;
        observer.disconnect();
        clearInterval(interval);
    }

    function scheduleScan() {
        if (timer !== null || done) return;
        timer = setTimeout(() => {
            timer = null;
            if (Date.now() - startedAt > SCAN_DURATION_MS) return stop();
            const [element, final] = choose();
            if (!element) return;
            // ponytail: one banner per page; a click that ends it stops the scan, so a fading banner's other
            //           buttons can't be clicked too. A second banner after that stays.
            if (final) stop();
            element.click();
        }, SCAN_INTERVAL_MS);
    }

    // Banners often appear late, or by a class change, so look again on changes and every second.
    observer.observe(document, { childList: true, subtree: true, attributes: true, attributeFilter: ["class", "style", "hidden"] });
    scheduleScan();
})();
