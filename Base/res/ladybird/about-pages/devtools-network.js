// personal: Roqu's DevTools, the Network panel: the tab's requests while DevTools are open, with their headers,
// response and timing. The browser keeps response bodies; one comes when the panel shows it.
const rowsView = document.querySelector("#network-rows");
const empty = document.querySelector("#network-empty");
const summary = document.querySelector("#network-summary");
const filter = document.querySelector("#network-filter");
const typeFilter = document.querySelector("#network-type");
const details = document.querySelector("#network-details");
const detailBody = document.querySelector("#network-detail-body");
const detailTabs = [...document.querySelectorAll('input[name="network-detail"]')];

const requests = new Map(); // id → request
let selectedId = null;
let pageStart = null;

const header = (headers, name) => headers?.find(([key]) => key.toLowerCase() === name)?.[1];

function mimeType(request) {
    return (header(request.responseHeaders, "content-type") ?? "").split(";")[0].trim().toLowerCase();
}

// The kind of a request, for the type filter and the Type column.
function kind(request) {
    const mime = mimeType(request);
    const initiator = request.initiator ?? "";
    if (request.isNavigation) return "document";
    // What the page asked for decides first: an image's 404 is still an image, even if the server answers with HTML.
    if (initiator === "img" || initiator === "image") return "image";
    if (initiator === "script") return "script";
    if (initiator === "video" || initiator === "audio") return "media";
    if (initiator === "fetch" || initiator === "xmlhttprequest") return "fetch";
    // A failed request without an initiator: its server's error page says nothing, its address may.
    if (request.status >= 400) {
        const extension = request.url.split(/[?#]/)[0].split(".").pop().toLowerCase();
        if (["png", "jpg", "jpeg", "gif", "webp", "avif", "svg", "ico"].includes(extension)) return "image";
        if (["js", "mjs"].includes(extension)) return "script";
        if (extension === "css") return "style";
        if (["woff", "woff2", "ttf", "otf"].includes(extension)) return "font";
    }
    if (mime === "text/html") return "document";
    if (mime === "text/css") return "style";
    if (mime.includes("javascript") || mime.includes("ecmascript")) return "script";
    if (mime.startsWith("image/")) return "image";
    if (mime.startsWith("font/") || mime.includes("font")) return "font";
    if (mime.startsWith("video/") || mime.startsWith("audio/")) return "media";
    if (mime.includes("json")) return "fetch";
    return "other";
}

function name(url) {
    try {
        const parsed = new URL(url);
        if (parsed.protocol === "data:") return url.slice(0, 40);
        const last = parsed.pathname.split("/").filter(Boolean).pop();
        return (last ?? parsed.host) + parsed.search;
    } catch {
        return url;
    }
}

function formatSize(bytes) {
    if (bytes === undefined) return "";
    if (bytes < 1024) return `${bytes} B`;
    if (bytes < 1024 * 1024) return `${(bytes / 1024).toFixed(1)} kB`;
    return `${(bytes / 1024 / 1024).toFixed(1)} MB`;
}

function formatTime(ms) {
    if (ms === undefined || !Number.isFinite(ms)) return "";
    if (ms < 1) return `${ms.toFixed(2)} ms`;
    return ms < 1000 ? `${Math.round(ms)} ms` : `${(ms / 1000).toFixed(2)} s`;
}

// How long a request took: from the browser's timing where it has one, else from when the panel heard of it.
function duration(request) {
    const timing = request.timing;
    if (timing) {
        const starts = [timing.dnsStart, timing.connectStart, timing.requestStart].filter(value => value > 0);
        if (starts.length && timing.responseEnd > 0) return (timing.responseEnd - Math.min(...starts)) / 1000;
    }
    return request.finishedAt !== undefined ? request.finishedAt - request.heardAt : undefined;
}

function matches(request) {
    const query = filter.value.trim().toLowerCase();
    if (query && !request.url.toLowerCase().includes(query)) return false;
    return typeFilter.value === "all" || kind(request) === typeFilter.value;
}

function cell(className, text, title) {
    const element = document.createElement("span");
    element.className = className;
    element.textContent = text;
    if (title) element.title = title;
    return element;
}

function updateRow(request) {
    let row = request.row;
    if (!row) {
        row = request.row = document.createElement("div");
        row.className = "network-row";
        row.setAttribute("role", "row");
        row.dataset.id = request.id;
        const atBottom = rowsView.parentElement.scrollHeight - rowsView.parentElement.scrollTop - rowsView.parentElement.clientHeight < 24;
        rowsView.append(row);
        if (atBottom) rowsView.parentElement.scrollTop = rowsView.parentElement.scrollHeight;
    }
    const status = request.error ? "failed" : (request.status ?? "pending");
    row.replaceChildren(
        cell("col-name", name(request.url), request.url),
        cell("col-status", String(status), request.error ?? request.statusText),
        cell("col-method", request.method),
        cell("col-type", mimeType(request) ? kind(request) : "", mimeType(request)),
        cell("col-size", request.cache === "cache" ? "(cache)" : formatSize(request.transferSize || request.size)),
        cell("col-time", formatTime(duration(request))),
        waterfallCell(request)
    );
    row.classList.toggle("failed", Boolean(request.error) || request.status >= 400);
    row.classList.toggle("pending", request.finishedAt === undefined);
    row.classList.toggle("selected", request.id === selectedId);
    row.hidden = !matches(request);
    empty.hidden = requests.size > 0;
}

// The waterfall spans from the first request to the last one's end, so it scales again as requests finish.
let waterfallSpan = 1;
function waterfallCell(request) {
    const element = cell("col-waterfall", "");
    const bar = document.createElement("span");
    bar.className = `waterfall-bar ${kind(request)}`;
    if (request.finishedAt === undefined) bar.classList.add("pending");
    element.append(bar);
    placeBar(request, bar);
    return element;
}

function placeBar(request, bar) {
    if (pageStart === null) return;
    const start = request.heardAt - pageStart;
    const end = (request.finishedAt ?? Date.now()) - pageStart;
    bar.style.left = `${Math.max(0, (start / waterfallSpan) * 100)}%`;
    bar.style.width = `${Math.max(0.3, ((end - start) / waterfallSpan) * 100)}%`;
}

let rescaleScheduled = false;
function rescaleWaterfall() {
    if (rescaleScheduled) return;
    rescaleScheduled = true;
    requestAnimationFrame(() => {
        rescaleScheduled = false;
        if (pageStart === null) return;
        const ends = [...requests.values()].map(request => (request.finishedAt ?? request.heardAt) - pageStart);
        waterfallSpan = Math.max(1, ...ends);
        for (const request of requests.values()) {
            const bar = request.row?.querySelector(".waterfall-bar");
            if (bar) placeBar(request, bar);
        }
    });
}

function updateSummary() {
    rescaleWaterfall();
    const all = [...requests.values()];
    const shown = all.filter(matches);
    const transferred = shown.reduce((total, request) => total + (request.transferSize || 0), 0);
    const finished = all.map(request => request.finishedAt).filter(value => value !== undefined);
    const finish = pageStart !== null && finished.length ? Math.max(...finished) - pageStart : undefined;
    const parts = [`${shown.length}${shown.length !== all.length ? ` of ${all.length}` : ""} requests`, `${formatSize(transferred)} transferred`];
    if (finish !== undefined) parts.push(`finished after ${formatTime(finish)}`);
    summary.textContent = parts.join(" · ");
}

function clear() {
    requests.clear();
    rowsView.replaceChildren();
    selectedId = null;
    details.hidden = true;
    pageStart = null;
    empty.hidden = false;
    updateSummary();
}

function applyFilter() {
    for (const request of requests.values()) if (request.row) request.row.hidden = !matches(request);
    updateSummary();
}

filter.addEventListener("input", applyFilter);
typeFilter.addEventListener("change", applyFilter);
document.querySelector("#network-clear").addEventListener("click", clear);
document.querySelector("#network-reload").addEventListener("click", () => ladybird.sendMessage("reloadPage"));

// HAR 1.2, the format other browsers' DevTools and HAR viewers read, of the requests in the list.
function harOf() {
    const headers = pairs => (pairs ?? []).map(([name, value]) => ({ name, value }));
    const entries = [...requests.values()].map(request => {
        const total = duration(request) ?? -1;
        const timing = request.timing;
        const wait = timing && timing.responseStart > 0 && timing.requestStart > 0 ? (timing.responseStart - timing.requestStart) / 1000 : -1;
        const receive = timing && timing.responseEnd > 0 && timing.responseStart > 0 ? (timing.responseEnd - timing.responseStart) / 1000 : -1;
        let queryString = [];
        try {
            queryString = [...new URL(request.url).searchParams].map(([name, value]) => ({ name, value }));
        } catch {}
        const entry = {
            startedDateTime: new Date(request.start ?? request.heardAt).toISOString(),
            time: total,
            request: {
                method: request.method,
                url: request.url,
                httpVersion: "HTTP/1.1",
                cookies: [],
                headers: headers(request.requestHeaders),
                queryString,
                headersSize: -1,
                bodySize: request.requestBodySize ?? 0,
            },
            response: {
                status: request.status ?? 0,
                statusText: request.statusText ?? "",
                httpVersion: "HTTP/1.1",
                cookies: [],
                headers: headers(request.responseHeaders),
                content: { size: request.size ?? 0, mimeType: mimeType(request) },
                redirectURL: header(request.responseHeaders, "location") ?? "",
                headersSize: -1,
                bodySize: request.transferSize ?? -1,
            },
            cache: {},
            timings: { send: 0, wait, receive },
        };
        if (request.requestBody) entry.request.postData = { mimeType: header(request.requestHeaders, "content-type") ?? "", text: request.requestBody };
        if (request.error) entry._error = request.error;
        return entry;
    });
    return JSON.stringify({ log: { version: "1.2", creator: { name: "Roqu Browser", version: "1" }, pages: [], entries } }, null, 2);
}

document.querySelector("#network-har").addEventListener("click", event => {
    ladybird.sendMessage("copyText", harOf());
    const button = event.currentTarget;
    button.textContent = "Copied";
    setTimeout(() => (button.textContent = "Copy all as HAR"), 1500);
});
document.querySelector("#network-details-close").addEventListener("click", () => {
    selectedId = null;
    details.hidden = true;
    rowsView.querySelectorAll(".selected").forEach(row => row.classList.remove("selected"));
});

rowsView.addEventListener("click", event => {
    const row = event.target.closest(".network-row");
    if (!row) return;
    selectedId = Number(row.dataset.id);
    rowsView.querySelectorAll(".selected").forEach(other => other.classList.remove("selected"));
    row.classList.add("selected");
    details.hidden = false;
    showDetails();
});

for (const tab of detailTabs) tab.addEventListener("change", showDetails);

function section(title) {
    const heading = document.createElement("h4");
    heading.textContent = title;
    detailBody.append(heading);
}

function headerRows(pairs) {
    for (const [name, value] of pairs) {
        const row = document.createElement("div");
        row.className = "header-row mono";
        row.append(cell("name", `${name}:`), cell("value", value));
        detailBody.append(row);
    }
}

function showDetails() {
    const request = requests.get(selectedId);
    if (!request) return;
    const tab = detailTabs.find(choice => choice.checked).value;
    detailBody.replaceChildren();
    if (tab === "headers") {
        // Copying goes through the browser, as a page may only write the clipboard after a click of its own.
        const copies = document.createElement("div");
        copies.className = "copy-buttons";
        const copyButton = (label, text) => {
            const button = Object.assign(document.createElement("button"), { className: "secondary-button", textContent: label });
            button.addEventListener("click", () => {
                ladybird.sendMessage("copyText", text());
                button.textContent = "Copied";
                setTimeout(() => (button.textContent = label), 1500);
            });
            return button;
        };
        copies.append(copyButton("Copy URL", () => request.url), copyButton("Copy as cURL", () => curlOf(request)));
        detailBody.append(copies);
        section("General");
        const general = [
            ["URL", request.url],
            ["Method", request.method],
            ["Status", request.error ?? (request.status !== undefined ? `${request.status} ${request.statusText ?? ""}`.trim() : "pending")],
        ];
        if (request.cache && request.cache !== "network") general.push(["Cache", request.cache === "cache" ? "from the cache" : "validated with the server"]);
        if (request.initiator) general.push(["Initiator", request.initiator]);
        headerRows(general);
        if (request.responseHeaders?.length) {
            section("Response headers");
            headerRows(request.responseHeaders);
        }
        section("Request headers");
        headerRows(request.requestHeaders ?? []);
        if (request.requestBodySize) {
            section(`Request body (${formatSize(request.requestBodySize)})`);
            const pre = document.createElement("pre");
            pre.className = "mono";
            pre.textContent = request.requestBody ?? "Binary or too big to show.";
            detailBody.append(pre);
        }
    } else if (tab === "response") {
        const loading = document.createElement("p");
        loading.className = "description";
        loading.textContent = "Loading…";
        detailBody.append(loading);
        ladybird.sendMessage("loadResponseBody", { id: request.id, mimeType: mimeType(request) });
    } else {
        showTiming(request);
    }
}

// The request as a curl command line, with its headers and body, quoted for a POSIX shell.
function curlOf(request) {
    const quote = text => `'${String(text).replaceAll("'", "'\\''")}'`;
    const parts = ["curl", quote(request.url)];
    if (request.method !== "GET") parts.push("-X", request.method);
    for (const [name, value] of request.requestHeaders ?? []) parts.push("-H", quote(`${name}: ${value}`));
    if (request.requestBody) parts.push("--data-raw", quote(request.requestBody));
    return parts.join(" ");
}

function showTiming(request) {
    const timing = request.timing;
    const total = duration(request);
    if (!timing || !total) {
        const text = document.createElement("p");
        text.className = "description";
        text.textContent = request.finishedAt === undefined ? "The request hasn't finished yet." : `It took ${formatTime(total)}.`;
        detailBody.append(text);
        return;
    }
    const starts = [timing.dnsStart, timing.connectStart, timing.requestStart].filter(value => value > 0);
    const origin = Math.min(...starts);
    const phases = [
        ["DNS lookup", timing.dnsStart, timing.dnsEnd],
        ["Connecting", timing.connectStart, timing.secureConnectStart > 0 ? timing.secureConnectStart : timing.connectEnd],
        ["TLS", timing.secureConnectStart, timing.connectEnd],
        ["Waiting for the server", timing.requestStart, timing.responseStart],
        ["Downloading", timing.responseStart, timing.responseEnd],
    ];
    section(`Timing (${formatTime(total)})`);
    for (const [label, start, end] of phases) {
        if (!(start > 0 && end >= start)) continue;
        const row = document.createElement("div");
        row.className = "timing-row";
        const track = document.createElement("div");
        const bar = document.createElement("div");
        bar.className = "timing-bar";
        bar.style.marginLeft = `${((start - origin) / 1000 / total) * 100}%`;
        bar.style.width = `${((end - start) / 1000 / total) * 100}%`;
        track.append(bar);
        row.append(cell("", label), track, cell("description", formatTime((end - start) / 1000)));
        detailBody.append(row);
    }
}

function showBody(data) {
    if (data.id !== selectedId || detailTabs.find(choice => choice.checked).value !== "response") return;
    detailBody.replaceChildren();
    const note = text => {
        const paragraph = document.createElement("p");
        paragraph.className = "description";
        paragraph.textContent = text;
        detailBody.append(paragraph);
    };
    if (data.missing) {
        const cache = requests.get(data.id)?.cache;
        if (cache === "cache" || cache === "validated") note("The response came from the browser's cache, so it has no body to show here.");
        else note("There is no response body (or it was dropped to save memory).");
        return;
    }
    if (data.truncated) note(`Only the first ${formatSize(data.size)} were kept.`);
    if (data.text !== undefined) {
        const copy = Object.assign(document.createElement("button"), { className: "secondary-button", textContent: "Copy response" });
        copy.addEventListener("click", () => {
            ladybird.sendMessage("copyText", data.text);
            copy.textContent = "Copied";
        });
        const bar = document.createElement("div");
        bar.className = "copy-buttons";
        bar.append(copy);
        detailBody.append(bar);
    }
    if (data.dataURL) {
        const image = document.createElement("img");
        image.src = data.dataURL;
        image.alt = "The response, an image";
        detailBody.append(image);
    } else if (data.text !== undefined) {
        const pre = document.createElement("pre");
        pre.className = "mono";
        let text = data.text;
        // JSON is shown indented.
        if (mimeType(requests.get(data.id)).includes("json")) {
            try {
                text = JSON.stringify(JSON.parse(text), null, 2);
            } catch {}
        }
        pre.textContent = text;
        detailBody.append(pre);
    } else {
        note(`Binary data, ${formatSize(data.size)}.`);
    }
}

document.addEventListener("WebUIMessage", event => {
    const { name: message, data } = event.detail;
    if (message === "networkRequest") {
        const request = { ...data, heardAt: Date.now() };
        if (pageStart === null || request.isNavigation) pageStart ??= request.heardAt;
        requests.set(data.id, request);
        updateRow(request);
        updateSummary();
    } else if (message === "networkResponse") {
        const request = requests.get(data.id);
        if (!request) return;
        Object.assign(request, data);
        updateRow(request);
    } else if (message === "networkFinished") {
        const request = requests.get(data.id);
        if (!request) return;
        Object.assign(request, data, { finishedAt: Date.now() });
        updateRow(request);
        updateSummary();
        if (request.id === selectedId) showDetails();
    } else if (message === "responseBody") {
        showBody(data);
    } else if (message === "navigationStarted") {
        if (document.querySelector("#network-preserve").checked) return;
        // A new page starts a new list; its own document request can have come in before.
        const kept = [...requests.values()].filter(request => request.isNavigation && request.url === data);
        clear();
        for (const request of kept) {
            request.row = null;
            requests.set(request.id, request);
            pageStart = request.heardAt;
            updateRow(request);
        }
        updateSummary();
    }
});
