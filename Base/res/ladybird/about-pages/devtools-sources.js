// personal: Roqu's DevTools, the Sources panel: the page's scripts, their code (only the lines in view are built, so a
// huge script scrolls smoothly), breakpoints, and the debugger: pausing, stepping, the call stack and its scopes.
import { gripOfValue, valueSpan } from "./devtools.js";

const LINE_HEIGHT = 18;
// A line longer than this (minified code) is shown without syntax colors, which would cost too much.
const MAX_COLORED_LINE = 2000;
const OVERSCAN = 30;

const sourceList = document.querySelector("#source-list");
const sourceFilter = document.querySelector("#source-filter");
const sourceTitle = document.querySelector("#source-title");
const sourceView = document.querySelector("#source-view");
const sourceLines = document.querySelector("#source-lines");
const resumeButton = document.querySelector("#debug-resume");
const stepButtons = ["#debug-over", "#debug-into", "#debug-out"].map(selector => document.querySelector(selector));
const pausedBanner = document.querySelector("#paused-banner");
const breakpointList = document.querySelector("#breakpoint-list");
const callStack = document.querySelector("#call-stack");
const scopes = document.querySelector("#scopes");

const keyOf = source => `${source.doc}:${source.script}`;
const sources = new Map(); // key → source description
const texts = new Map(); // key → its lines
const breakpoints = new Map(); // key → Map(line → { condition })
let selectedKey = null;
// Breakpoints of the page before a navigation, by the script's URL: set again once the same script comes.
const carriedBreakpoints = new Map(); // url → Map(line → { condition })
let visible = false;
let attached = false;
let paused = null; // { frames, frame (index), line, key }

// The page's style sheets come along in the list, by their index in the browser's list ("css:<index>").
const prettyButton = document.querySelector("#pretty-print");
const showingPretty = new Set(); // keys shown laid out
const isCSS = key => key.startsWith("css:");

function addSource(source) {
    const key = keyOf(source);
    sources.set(key, source);
    const carried = source.url ? carriedBreakpoints.get(source.url) : null;
    if (carried) {
        carriedBreakpoints.delete(source.url);
        for (const [line, { condition }] of carried) setBreakpoint(key, line, condition);
    }
}

function nameOf(source) {
    if (source.css && !source.url) return `<style> ${source.index}`;
    const url = source.url ?? source.displayUrl;
    try {
        const parsed = new URL(url);
        const last = parsed.pathname.split("/").filter(Boolean).pop();
        return source.inline ? `(inline) ${last ?? parsed.host}` : (last ?? parsed.host) + parsed.search;
    } catch {
        return url || "(script)";
    }
}

function groupOf(source) {
    try {
        return new URL(source.url ?? source.displayUrl).host || "this page";
    } catch {
        return "this page";
    }
}

let listRenderScheduled = false;
function renderList() {
    if (listRenderScheduled) return;
    listRenderScheduled = true;
    requestAnimationFrame(() => {
        listRenderScheduled = false;
        const query = sourceFilter.value.trim().toLowerCase();
        const groups = new Map();
        for (const [key, source] of sources) {
            const name = nameOf(source);
            if (query && !`${name} ${source.url ?? ""}`.toLowerCase().includes(query)) continue;
            const group = groupOf(source);
            if (!groups.has(group)) groups.set(group, []);
            groups.get(group).push([key, source, name]);
        }
        const fragment = document.createDocumentFragment();
        for (const [group, entries] of [...groups].sort(([a], [b]) => a.localeCompare(b))) {
            fragment.append(Object.assign(document.createElement("div"), { className: "source-group", textContent: group }));
            for (const [key, source, name] of entries.sort((a, b) => a[2].localeCompare(b[2]))) {
                const item = document.createElement("button");
                item.className = "source-item";
                item.classList.toggle("selected", key === selectedKey);
                item.title = source.url ?? source.displayUrl;
                const icon = document.createElement("span");
                icon.className = source.css ? "file-icon css" : source.inline ? "file-icon inline" : "file-icon";
                item.append(icon, name);
                item.addEventListener("click", () => openSource(key));
                fragment.append(item);
            }
        }
        sourceList.replaceChildren(fragment);
    });
}

sourceFilter.addEventListener("input", renderList);

function openSource(key, line = null) {
    selectedKey = key;
    renderList();
    const source = sources.get(key);
    sourceTitle.textContent = source ? (source.url ?? source.displayUrl ?? nameOf(source)) : "";
    prettyButton.hidden = false;
    prettyButton.classList.toggle("primary-button", showingPretty.has(key));
    prettyButton.classList.toggle("secondary-button", !showingPretty.has(key));
    if (texts.has(key)) {
        showCode(line);
        return;
    }
    sourceLines.replaceChildren();
    sourceLines.style.height = "0";
    sourceTitle.textContent += " (loading…)";
    pendingLine = line;
    if (isCSS(key)) ladybird.sendMessage("loadStyleSheet", source.index);
    else ladybird.sendMessage("loadSource", { doc: source.doc, script: source.script });
}

// The { } button: the code laid out to read, and back. Breakpoints are set in the code as it came.
prettyButton.addEventListener("click", () => {
    if (selectedKey === null) return;
    const key = selectedKey;
    if (showingPretty.has(key)) {
        showingPretty.delete(key);
        openSource(key);
        return;
    }
    if (texts.has(`${key}:pretty`)) {
        showingPretty.add(key);
        openSource(key);
        return;
    }
    ladybird.sendMessage("prettyPrint", { key, text: (texts.get(key) ?? []).join("\n"), css: isCSS(key) });
});

let pendingLine = null;

// Syntax colors for one line of JavaScript or CSS: keywords, strings, numbers, comments, properties after a dot.
const KEYWORDS = new Set(
    "async await break case catch class const continue debugger default delete do else export extends false finally for function if import in instanceof let new null of return static super switch this throw true try typeof undefined var void while with yield".split(" ")
);
const TOKEN = /(\/\/.*$|\/\*.*?(?:\*\/|$))|("(?:[^"\\]|\\.)*"?|'(?:[^'\\]|\\.)*'?|`(?:[^`\\]|\\.)*`?)|(\b\d[\d_.]*(?:e[+-]?\d+)?n?\b|\b0x[\da-f]+\b)|(\.[A-Za-z_$][\w$]*)|([A-Za-z_$][\w$]*)/gi;

function colorLine(text, element) {
    if (text.length > MAX_COLORED_LINE) {
        element.textContent = text;
        return;
    }
    let last = 0;
    for (const match of text.matchAll(TOKEN)) {
        const [token, comment, string, number, property, word] = match;
        let className = null;
        if (comment) className = "tok-comment";
        else if (string) className = "tok-string";
        else if (number) className = "tok-number";
        else if (property) className = "tok-property";
        else if (word && KEYWORDS.has(word)) className = "tok-keyword";
        if (!className) continue;
        if (match.index > last) element.append(text.slice(last, match.index));
        if (property) {
            element.append(".");
            element.append(Object.assign(document.createElement("span"), { className, textContent: token.slice(1) }));
        } else {
            element.append(Object.assign(document.createElement("span"), { className, textContent: token }));
        }
        last = match.index + token.length;
    }
    if (last < text.length) element.append(text.slice(last));
}

let renderedRange = null;
function showCode(line = null) {
    const lines = shownLines() ?? [];
    sourceLines.style.height = `${lines.length * LINE_HEIGHT}px`;
    // Wide enough for its longest line (capped), so it scrolls sideways.
    const longest = Math.min(lines.reduce((max, text) => Math.max(max, text.length), 0), 20000);
    sourceLines.style.width = `max(100%, ${longest * 7.3 + 90}px)`;
    renderedRange = null;
    if (line !== null) sourceView.scrollTop = Math.max(0, (line - 1) * LINE_HEIGHT - sourceView.clientHeight / 3);
    renderVisibleLines();
}

const shownLines = () => texts.get(showingPretty.has(selectedKey) ? `${selectedKey}:pretty` : selectedKey);

function renderVisibleLines() {
    const lines = shownLines();
    if (!lines) return;
    const first = Math.max(0, Math.floor(sourceView.scrollTop / LINE_HEIGHT) - OVERSCAN);
    const last = Math.min(lines.length, Math.ceil((sourceView.scrollTop + sourceView.clientHeight) / LINE_HEIGHT) + OVERSCAN);
    if (renderedRange && renderedRange[0] === first && renderedRange[1] === last) return;
    renderedRange = [first, last];
    const lineBreakpoints = showingPretty.has(selectedKey) ? null : breakpoints.get(selectedKey);
    const currentLine = paused && paused.key === selectedKey ? paused.line : null;
    const fragment = document.createDocumentFragment();
    for (let index = first; index < last; index++) {
        const number = index + 1;
        const row = document.createElement("div");
        row.className = "code-line";
        row.style.top = `${index * LINE_HEIGHT}px`;
        row.dataset.line = number;
        const breakpoint = lineBreakpoints?.get(number);
        if (breakpoint) row.classList.add("breakpoint");
        if (breakpoint?.condition) row.classList.add("conditional");
        if (number === currentLine) row.classList.add("current");
        const gutter = Object.assign(document.createElement("span"), { className: "gutter", textContent: String(number) });
        const code = document.createElement("span");
        code.className = "code";
        colorLine(lines[index], code);
        row.append(gutter, code);
        fragment.append(row);
    }
    sourceLines.replaceChildren(fragment);
}

let scrollScheduled = false;
sourceView.addEventListener("scroll", () => {
    if (scrollScheduled) return;
    scrollScheduled = true;
    requestAnimationFrame(() => {
        scrollScheduled = false;
        renderVisibleLines();
    });
});

// Breakpoints: a click on a line number sets or removes one; a right click sets one with a condition.
function setBreakpoint(key, line, condition = "") {
    const source = sources.get(key);
    if (!source) return;
    if (!breakpoints.has(key)) breakpoints.set(key, new Map());
    breakpoints.get(key).set(line, { condition });
    ensureAttached();
    ladybird.sendMessage("debugger", { action: "setBreakpoint", doc: source.doc, script: source.script, url: source.url ?? source.displayUrl, line, condition });
    refreshBreakpoints();
}

function removeBreakpoint(key, line) {
    const source = sources.get(key);
    breakpoints.get(key)?.delete(line);
    if (source) ladybird.sendMessage("debugger", { action: "removeBreakpoint", doc: source.doc, script: source.script, url: source.url ?? source.displayUrl, line });
    refreshBreakpoints();
}

function refreshBreakpoints() {
    renderedRange = null;
    renderVisibleLines();
    const items = [];
    for (const [key, lines] of breakpoints) {
        for (const [line, { condition }] of lines) {
            const item = document.createElement("div");
            item.className = "breakpoint-item";
            const label = document.createElement("span");
            label.textContent = `${nameOf(sources.get(key) ?? {})}:${line}${condition ? ` if ${condition}` : ""}`;
            const remove = Object.assign(document.createElement("button"), { className: "link-button", textContent: "Remove" });
            remove.addEventListener("click", event => {
                event.stopPropagation();
                removeBreakpoint(key, line);
            });
            item.append(label, remove);
            item.addEventListener("click", () => openSource(key, line));
            items.push(item);
        }
    }
    if (items.length) breakpointList.replaceChildren(...items);
    else breakpointList.replaceChildren(Object.assign(document.createElement("p"), { className: "description", textContent: "Click a line number to add one." }));
}

sourceLines.addEventListener("click", event => {
    const gutter = event.target.closest(".gutter");
    if (!gutter || selectedKey === null || isCSS(selectedKey) || showingPretty.has(selectedKey)) return;
    const line = Number(gutter.parentElement.dataset.line);
    if (breakpoints.get(selectedKey)?.has(line)) removeBreakpoint(selectedKey, line);
    else setBreakpoint(selectedKey, line);
});

sourceLines.addEventListener("contextmenu", event => {
    const gutter = event.target.closest(".gutter");
    if (!gutter || selectedKey === null || isCSS(selectedKey) || showingPretty.has(selectedKey)) return;
    event.preventDefault();
    const line = Number(gutter.parentElement.dataset.line);
    const condition = window.prompt(`Pause at line ${line} only if:`, breakpoints.get(selectedKey)?.get(line)?.condition ?? "");
    if (condition !== null) setBreakpoint(selectedKey, line, condition);
});

// The debugger is attached once Sources has shown (or a breakpoint is set), and stays until DevTools close.
function ensureAttached() {
    if (attached) return;
    attached = true;
    ladybird.sendMessage("debugger", { action: "attach" });
    configure();
}

function configure() {
    ladybird.sendMessage("debugger", {
        action: "configure",
        pauseOnExceptions: document.querySelector("#pause-exceptions").checked,
        pauseOnCaught: document.querySelector("#pause-caught").checked,
        skipBreakpoints: document.querySelector("#skip-breakpoints").checked,
    });
}

for (const selector of ["#pause-exceptions", "#pause-caught", "#skip-breakpoints"]) document.querySelector(selector).addEventListener("change", configure);

function debuggerAction(action) {
    ensureAttached();
    ladybird.sendMessage("debugger", { action });
}

resumeButton.addEventListener("click", () => debuggerAction(paused ? "resume" : "pause"));
stepButtons[0].addEventListener("click", () => debuggerAction("stepOver"));
stepButtons[1].addEventListener("click", () => debuggerAction("stepInto"));
stepButtons[2].addEventListener("click", () => debuggerAction("stepOut"));

document.addEventListener("keydown", event => {
    if (!visible && !paused) return;
    if (event.key === "F8") debuggerAction(paused ? "resume" : "pause");
    else if (event.key === "F10" && paused) debuggerAction("stepOver");
    else if (event.key === "F11" && paused) debuggerAction(event.shiftKey ? "stepOut" : "stepInto");
    else return;
    event.preventDefault();
});

const REASONS = {
    breakpoint: "Paused on a breakpoint",
    breakpointConditionThrown: "Paused: a breakpoint's condition threw",
    debuggerStatement: "Paused on a debugger statement",
    entry: "Paused",
    exception: "Paused on an exception",
    step: "Paused",
};

function selectFrame(index) {
    if (!paused) return;
    paused.frame = index;
    const frame = paused.frames[index];
    callStack.querySelectorAll(".frame").forEach((element, i) => element.classList.toggle("selected", i === index));
    const key = keyOf(frame.source);
    if (!sources.has(key)) {
        sources.set(key, frame.source);
        renderList();
    }
    paused.key = key;
    paused.line = frame.line;
    openSource(key, frame.line);
    scopes.replaceChildren(Object.assign(document.createElement("p"), { className: "description", textContent: "Loading…" }));
    ladybird.sendMessage("debugger", { action: "scopes", frame: frame.id });
}

function showPaused(data) {
    paused = { frames: data.frames, frame: 0, line: null, key: null };
    resumeButton.textContent = "▶";
    resumeButton.title = "Resume (F8)";
    resumeButton.classList.add("paused");
    for (const button of stepButtons) button.disabled = false;
    pausedBanner.hidden = false;
    pausedBanner.textContent = REASONS[data.reason] ?? "Paused";
    if (data.message) pausedBanner.textContent += `: ${data.message}`;
    if (data.exception) pausedBanner.append(" ", valueSpan(gripOfValue(data.exception, true), 1));
    callStack.replaceChildren(
        ...data.frames.map((frame, index) => {
            const element = document.createElement("div");
            element.className = "frame";
            element.append(
                Object.assign(document.createElement("span"), { textContent: frame.name || "(anonymous)" }),
                Object.assign(document.createElement("span"), { className: "where", textContent: `${nameOf(frame.source)}:${frame.line}` })
            );
            element.addEventListener("click", () => selectFrame(index));
            return element;
        })
    );
    // DevTools come to the debugger when the page stops.
    document.dispatchEvent(new CustomEvent("devtools-show-panel", { detail: "sources" }));
    if (data.frames.length) selectFrame(0);
}

function showResumed() {
    paused = null;
    resumeButton.textContent = "⏸";
    resumeButton.title = "Pause (F8)";
    resumeButton.classList.remove("paused");
    for (const button of stepButtons) button.disabled = true;
    pausedBanner.hidden = true;
    callStack.replaceChildren(Object.assign(document.createElement("p"), { className: "description", textContent: "Not paused." }));
    scopes.replaceChildren(Object.assign(document.createElement("p"), { className: "description", textContent: "Not paused." }));
    renderedRange = null;
    renderVisibleLines();
}

const SCOPE_NAMES = { block: "Block", function: "Local", object: "Global" };

function showScopes(data) {
    if (!paused || paused.frames[paused.frame]?.id !== data.frame) return;
    const groups = data.environments.map((environment, index) => {
        const details = document.createElement("details");
        details.className = "scope-group";
        details.open = index === 0 || environment.type === "function";
        const summary = document.createElement("summary");
        summary.textContent = environment.function ? `${SCOPE_NAMES[environment.type]} (${environment.function})` : SCOPE_NAMES[environment.type];
        details.append(summary);
        for (const binding of environment.bindings) {
            const row = document.createElement("div");
            row.className = "binding";
            row.append(Object.assign(document.createElement("span"), { className: "property-name", textContent: `${binding.name}: ` }), valueSpan(gripOfValue(binding.value, true), 1));
            details.append(row);
        }
        if (environment.object && !environment.bindings.length) {
            const row = document.createElement("div");
            row.className = "binding";
            row.append(valueSpan(gripOfValue(environment.object, true), 1));
            details.append(row);
        }
        return details;
    });
    scopes.replaceChildren(...(groups.length ? groups : [Object.assign(document.createElement("p"), { className: "description", textContent: "No variables." })]));
}

document.addEventListener("devtools-panel", event => {
    const shown = event.detail === "sources";
    if (shown === visible) return;
    visible = shown;
    if (shown) {
        ensureAttached();
        if (sources.size === 0) {
            ladybird.sendMessage("loadSources");
            ladybird.sendMessage("loadStyleSheets");
        }
        renderedRange = null;
        requestAnimationFrame(renderVisibleLines);
    }
});

document.addEventListener("WebUIMessage", event => {
    const { name, data } = event.detail;
    if (name === "sources") {
        for (const source of data) addSource(source);
        renderList();
    } else if (name === "sourceAdded") {
        addSource(data);
        renderList();
    } else if (name === "styleSheets") {
        for (const sheet of data) sources.set(`css:${sheet.index}`, { ...sheet, css: true, displayUrl: sheet.url });
        renderList();
    } else if (name === "styleSheet") {
        const key = `css:${data.index}`;
        texts.set(key, data.text.split(/\r\n|\r|\n/));
        if (key === selectedKey) {
            sourceTitle.textContent = sourceTitle.textContent.replace(" (loading…)", "");
            showCode(pendingLine);
            pendingLine = null;
        }
    } else if (name === "prettyPrinted") {
        texts.set(`${data.key}:pretty`, data.text.split("\n"));
        showingPretty.add(data.key);
        if (data.key === selectedKey) openSource(data.key);
    } else if (name === "source") {
        const key = keyOf(data);
        texts.set(key, data.error ? [`// ${data.error}`] : data.text.split(/\r\n|\r|\n/));
        if (key === selectedKey) {
            sourceTitle.textContent = sourceTitle.textContent.replace(" (loading…)", "");
            showCode(pendingLine);
            pendingLine = null;
        }
    } else if (name === "paused") {
        showPaused(data);
    } else if (name === "resumed") {
        showResumed();
    } else if (name === "scopes") {
        showScopes(data);
    } else if (name === "navigationStarted") {
        // A new page has new scripts; breakpoints are kept by the script's URL and line, as other browsers keep them.
        for (const [key, lines] of breakpoints) {
            const url = sources.get(key)?.url;
            if (url && lines.size) carriedBreakpoints.set(url, new Map(lines));
        }
        breakpoints.clear();
        refreshBreakpoints();
        sources.clear();
        texts.clear();
        selectedKey = null;
        sourceLines.replaceChildren();
        sourceTitle.textContent = "Choose a script to see its code.";
        renderList();
        showingPretty.clear();
        if (visible) {
            ladybird.sendMessage("loadSources");
            ladybird.sendMessage("loadStyleSheets");
        }
    }
});
