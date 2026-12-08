const contentBlockerLists = document.querySelector("#content-blocker-lists");
const languageLists = document.querySelector("#language-content-blocker-lists");
const updateLists = document.querySelector("#update-content-blocker-lists");
const addFilterList = document.querySelector("#add-filter-list");
const addFilterListForm = document.querySelector("#add-filter-list-form");
const subscriptionUrl = document.querySelector("#custom-content-blocker-subscription-url");
const addSubscription = document.querySelector("#add-content-blocker-subscription");
const subscriptionStatus = document.querySelector("#custom-content-blocker-subscription-status");
const localListPicker = document.querySelector("#local-content-blocker-list-picker");
const importLocalList = document.querySelector("#import-local-content-blocker-list");
const localListStatus = document.querySelector("#local-content-blocker-list-status");
const disabledSitesSection = document.querySelector("#content-blocker-disabled-sites-section");
const disabledSites = document.querySelector("#content-blocker-disabled-sites");
const customFilters = document.querySelector("#custom-content-blocker-filters");
const saveCustomFilters = document.querySelector("#save-custom-content-blocker-filters");
const customFiltersStatus = document.querySelector("#custom-content-blocker-filters-status");
const enableContentBlocking = document.querySelector("#enable-content-blocking");
const roquBlocking = document.querySelector("#roqu-blocking");
const roquYouTube = document.querySelector("#roqu-youtube");

const maximumCustomFilterSize = 4 * 1024 * 1024;

let updateTimer;
let savedCustomFilters = "";
let lastRoquSettings = {};

function createListRow(list, removable = false) {
    const row = document.querySelector("#filter-list-row").content.firstElementChild.cloneNode(true);
    const toggle = row.querySelector("input");
    const label = row.querySelector("label");
    const labelText = row.querySelector(".label");
    const details = row.querySelector(".description");

    const id = `content-blocker-list-${list.identifier}`;
    const name = list.name ?? list.url;

    toggle.id = id;
    label.htmlFor = id;
    labelText.textContent = name;

    // A list added by the user has no description of its own, so it is described by where it comes from.
    details.textContent = list.description || (list.url ? new URL(list.url).host : "Local file");

    toggle.checked = list.enabled;
    toggle.addEventListener("change", () => {
        ladybird.sendMessage("setContentBlockerListEnabled", { identifier: list.identifier, enabled: toggle.checked });
    });

    const remove = row.querySelector("button");
    if (removable) {
        remove.setAttribute("aria-label", `Remove ${name}`);
        remove.addEventListener("click", () => ladybird.sendMessage("removeContentBlockerList", list.identifier));
    } else {
        remove.remove();
    }

    return row;
}

// personal: a switch of Roqu's own blocking, in the look of a filter list's row.
function createRoquRow(id, name, description, enabled, onChange) {
    const row = document.querySelector("#filter-list-row").content.firstElementChild.cloneNode(true);
    const toggle = row.querySelector("input");
    toggle.id = id;
    row.querySelector("label").htmlFor = id;
    row.querySelector(".label").textContent = name;
    row.querySelector(".description").textContent = description;
    row.querySelector("button").remove();
    toggle.checked = enabled;
    toggle.addEventListener("change", () => onChange(toggle.checked));
    return row;
}

// personal: answering cookie banners: a switch, and a choice between rejecting (accepting only when there's no
// other way) and accepting everything.
function createCookieBannerRow(contentBlockers) {
    const send = () =>
        ladybird.sendMessage("setCookieBanners", { enabled: row.querySelector("input").checked, acceptAll: mode.value === "accept" });
    const row = createRoquRow(
        "roqu-cookie-banners",
        "Cookie banners",
        "Answers cookie dialogs by itself",
        contentBlockers.cookieBanners,
        send
    );
    const mode = document.createElement("select");
    mode.id = "roqu-cookie-banners-mode";
    mode.innerHTML = `
        <option value="reject">Reject, accept only if required</option>
        <option value="accept">Accept all</option>`;
    mode.value = contentBlockers.cookieBannersAcceptAll ? "accept" : "reject";
    mode.disabled = !contentBlockers.cookieBanners;
    mode.addEventListener("change", send);
    row.append(mode);
    return row;
}

function loadRoquBlocking(settings) {
    const rows = [
        createRoquRow(
            "roqu-response-rewrites",
            "Rewrite responses",
            "Takes ads out of pages before they load, by the rules in ResponseRewrites.txt",
            settings.contentBlockers.responseRewrites,
            enabled => ladybird.sendMessage("setResponseRewritesEnabled", enabled)
        ),
        createCookieBannerRow(settings.contentBlockers),
        createRoquRow(
            "roqu-ubo-scriptlets",
            "uBlock Origin scriptlets",
            "Runs the scriptlets of the filter lists (needs the uBlock filters lists)",
            settings.contentBlockers.uboScriptlets,
            enabled => ladybird.sendMessage("setUboScriptletsEnabled", enabled)
        ),
    ];
    for (const script of settings.userScripts ?? []) {
        rows.push(
            createRoquRow(`roqu-user-script-${script.fileName}`, script.name, `User script ${script.fileName}`, script.enabled, enabled =>
                ladybird.sendMessage("setUserScriptEnabled", { fileName: script.fileName, enabled })
            )
        );
    }
    roquBlocking.replaceChildren(...rows);
}

// personal: the options of Roqu's YouTube script (Base/res/ladybird/youtube-options.js), by the names it knows them by.
const YOUTUBE_OPTION_GROUPS = [
    {
        name: "Shorts",
        options: [
            { id: "hideShorts", label: "Hide Shorts", description: "Shorts shelves and Shorts in feeds, search, channels and the sidebar" },
            { id: "shortsAsVideos", label: "Open Shorts as normal videos", description: "Shorts play in the normal player, with its controls" },
        ],
    },
    {
        name: "Home",
        options: [
            { id: "homeFeed", label: "Hide recommendations", description: "The home page shows no videos" },
            { id: "homeChips", label: "Hide topic chips", description: "The row of topics above the home page's videos" },
            { id: "homeShelves", label: "Hide extra shelves", description: "News, posts and other shelves between the home page's videos" },
            { id: "homeToSubscriptions", label: "Open Subscriptions instead of Home", description: "The logo and the home page lead to your subscriptions" },
        ],
    },
    {
        name: "Video page",
        options: [
            { id: "related", label: "Hide suggested videos", description: "The videos next to or below the player" },
            { id: "endScreen", label: "Hide the end screen", description: "Suggestions, end cards and the autoplay countdown at the end of a video" },
            { id: "cards", label: "Hide info cards", description: "Cards and the channel's watermark over the video" },
            { id: "resumeSaved", label: "Resume where you left off", description: "Reloading a video continues where you stopped, not at the time in the link it was opened from" },
            { id: "noAutoplay", label: "Turn off autoplay", description: "The next video doesn't start by itself" },
            { id: "comments", label: "Hide comments", description: "" },
            { id: "description", label: "Hide the description", description: "" },
            { id: "merch", label: "Hide merch and tickets", description: "Shopping and ticket shelves below the video" },
            { id: "joinButton", label: "Hide the Join button", description: "Channel memberships" },
            { id: "infoPanels", label: "Hide information panels", description: "Context and fact-check boxes below the video" },
        ],
    },
    {
        name: "Live streams",
        options: [{ id: "liveChat", label: "Hide the live chat", description: "Also the chat replay of past streams" }],
    },
    {
        name: "Everywhere",
        options: [
            { id: "mixes", label: "Hide mixes", description: "Playlists YouTube puts together, everywhere" },
            { id: "searchShelves", label: "Hide extra shelves in search", description: "\"People also watched\", \"For you\" and the like" },
            { id: "playables", label: "Hide Playables", description: "YouTube's games, in the sidebar and on the home page" },
            { id: "explore", label: "Hide Explore and More from YouTube", description: "Those sidebar sections: trending, music, gaming, Premium and the like" },
            { id: "notifications", label: "Hide notifications", description: "The bell and its count in the top bar" },
        ],
    },
];

function loadYouTubeOptions(contentBlockers) {
    const enabled = new Set(contentBlockers.youtubeOptions ?? []);
    const children = [];
    for (const group of YOUTUBE_OPTION_GROUPS) {
        const heading = document.createElement("div");
        heading.className = "youtube-option-group";
        heading.textContent = group.name;
        const list = document.createElement("div");
        list.className = "boxed-list";
        list.append(
            ...group.options.map(option =>
                createRoquRow(`roqu-youtube-${option.id}`, option.label, option.description, enabled.has(option.id), on =>
                    ladybird.sendMessage("setYouTubeOption", { name: option.id, enabled: on })
                )
            )
        );
        children.push(heading, list);
    }
    roquYouTube.replaceChildren(...children);
}

function createDisabledSiteRow(site) {
    const row = document.createElement("div");

    const tile = document.createElement("span");
    tile.className = "letter-tile";
    tile.setAttribute("aria-hidden", "true");
    tile.textContent = site.charAt(0).toUpperCase();

    const name = document.createElement("span");
    name.className = "item-name";
    name.textContent = site;

    const turnBackOn = document.createElement("button");
    turnBackOn.className = "link-button";
    turnBackOn.textContent = "Turn back on";
    turnBackOn.setAttribute("aria-label", `Turn content blocking back on for ${site}`);
    turnBackOn.addEventListener("click", () => {
        ladybird.sendMessage("setContentBlockerEnabledForSite", { site, enabled: true });
    });

    row.append(tile, name, turnBackOn);
    return row;
}

function loadSettings(settings) {
    if (Object.hasOwn(settings, "contentBlockers") || Object.hasOwn(settings, "userScripts")) {
        // A partial update may bring only one of the two; keep the other from before.
        lastRoquSettings = { ...lastRoquSettings, ...settings };
        if (lastRoquSettings.contentBlockers) loadRoquBlocking(lastRoquSettings);
    }

    if (Object.hasOwn(settings, "contentBlockers")) {
        const contentBlockers = settings.contentBlockers;
        enableContentBlocking.checked = contentBlockers.enabled;
        loadYouTubeOptions(contentBlockers);

        if (customFilters.value === savedCustomFilters) {
            customFilters.value = contentBlockers.customFilters;
        }

        savedCustomFilters = contentBlockers.customFilters;

        const sites = [...(contentBlockers.disabledSites ?? [])].sort();
        disabledSites.replaceChildren(...sites.map(createDisabledSiteRow));
        disabledSitesSection.hidden = sites.length === 0;
    }

    if (Object.hasOwn(settings, "contentBlockerLists")) {
        contentBlockerLists.replaceChildren();
        languageLists.replaceChildren();

        for (const list of settings.contentBlockerLists) {
            const container = list.builtIn && list.languageSpecific ? languageLists : contentBlockerLists;
            container.append(createListRow(list, !list.builtIn));
        }
    }

    if (Object.hasOwn(settings, "contentBlockerListUpdateInProgress")) {
        updateLists.disabled = settings.contentBlockerListUpdateInProgress;
        updateLists.innerText = settings.contentBlockerListUpdateInProgress ? "Updating…" : "Update enabled lists";

        clearInterval(updateTimer);
        if (settings.contentBlockerListUpdateInProgress) {
            updateTimer = setInterval(() => ladybird.sendMessage("refreshSettings"), 1000);
        }
    }
}

addFilterList.addEventListener("click", () => {
    addFilterListForm.hidden = !addFilterListForm.hidden;
    addFilterList.setAttribute("aria-expanded", String(!addFilterListForm.hidden));
    if (!addFilterListForm.hidden) subscriptionUrl.focus();
});

enableContentBlocking.addEventListener("change", () => {
    ladybird.sendMessage("setContentBlockerEnabled", enableContentBlocking.checked);
});

addSubscription.addEventListener("click", () => {
    subscriptionUrl.value = ensureURLHasScheme(subscriptionUrl.value);
    if (!subscriptionUrl.reportValidity() || subscriptionUrl.value.length === 0) {
        return;
    }
    const url = new URL(subscriptionUrl.value);
    if (url.protocol !== "http:" && url.protocol !== "https:") {
        subscriptionStatus.innerText = "Enter an HTTP or HTTPS URL.";
        return;
    }
    ladybird.sendMessage("addCustomContentBlockerSubscription", subscriptionUrl.value);
    subscriptionUrl.value = "";
});

updateLists.addEventListener("click", () => {
    ladybird.sendMessage("updateContentBlockerLists");
});

importLocalList.addEventListener("click", () => localListPicker.click());
localListPicker.addEventListener("change", async () => {
    const file = localListPicker.files[0];
    if (!file) {
        return;
    }
    if (file.size > 64 * 1024 * 1024) {
        localListStatus.innerText = "The selected list is larger than 64 MiB.";
        localListPicker.value = "";
        return;
    }
    const data = {
        name: file.name,
        contents: await file.text(),
    };
    // IPC's JSON serializer uses six-byte escapes for carriage returns and form feeds.
    const serialized = JSON.stringify(data, (_, value) =>
        typeof value === "string" ? value.replace(/[\r\f]/g, "\0") : value
    );
    // Leave room for the IPC message headers and method name.
    const maximumPayloadSize = 64 * 1024 * 1024 - 1024;
    if (
        serialized.length > maximumPayloadSize ||
        new TextEncoder().encode(serialized).byteLength > maximumPayloadSize
    ) {
        localListStatus.innerText = "The encoded list is too large to import.";
        localListPicker.value = "";
        return;
    }
    ladybird.sendMessage("importLocalContentBlockerList", data);
    localListPicker.value = "";
});

saveCustomFilters.addEventListener("click", () => {
    if (new TextEncoder().encode(customFilters.value).byteLength > maximumCustomFilterSize) {
        customFiltersStatus.innerText = "Custom filters must be 4 MiB or smaller.";
        customFilters.focus();
        return;
    }
    ladybird.sendMessage("setCustomContentBlockerFilters", customFilters.value);
    customFiltersStatus.innerText = "Saved";
});

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name === "loadSettings") {
        loadSettings(event.detail.data);
    } else if (event.detail.name === "contentBlockerResult") {
        const result = event.detail.data;
        const status = result.operation === "subscription" ? subscriptionStatus : localListStatus;
        status.innerText = result.message;
    }
});
