// personal: Roqu's own DevTools, docked below a tab (about:devtools?tab=<the tab's view ID>). For now the console:
// the page's messages, and JavaScript to run in it.
const messages = document.querySelector("#messages");
const empty = document.querySelector("#empty");
const input = document.querySelector("#input");
const filter = document.querySelector("#filter");
const status = document.querySelector("#status");

const tabId = Number(new URLSearchParams(location.search).get("tab"));
const history = [];
let historyIndex = 0;

// Values come as the page sends them to DevTools: a primitive as itself, anything else as a "grip", an object with a
// type and, for objects, a class and a preview.
function formatGrip(grip, depth = 0) {
    if (grip === null) return { text: "null", kind: "null" };
    if (typeof grip === "string") return { text: depth ? JSON.stringify(grip) : grip, kind: depth ? "string" : "" };
    if (typeof grip === "number") return { text: Object.is(grip, -0) ? "-0" : String(grip), kind: "number" };
    if (typeof grip === "boolean") return { text: String(grip), kind: "boolean" };
    if (typeof grip !== "object") return { text: String(grip), kind: "" };

    switch (grip.type) {
        case "undefined":
            return { text: "undefined", kind: "null" };
        case "null":
            return { text: "null", kind: "null" };
        case "NaN":
        case "Infinity":
        case "-Infinity":
        case "-0":
            return { text: grip.type, kind: "number" };
        case "BigInt":
            return { text: `${grip.text}n`, kind: "number" };
        case "symbol":
            return { text: grip.name ? `Symbol(${grip.name})` : "Symbol()", kind: "" };
        case "longString":
            return { text: depth ? JSON.stringify(`${grip.initial}…`) : `${grip.initial}…`, kind: depth ? "string" : "" };
        case "object":
            return { text: formatObject(grip, depth), kind: "" };
        default:
            return { text: JSON.stringify(grip), kind: "" };
    }
}

function formatObject(grip, depth) {
    const className = grip.class ?? "Object";
    const preview = grip.preview;
    if (className === "Function") return `ƒ ${grip.name ?? grip.displayName ?? ""}()`;
    if (preview?.kind === "ArrayLike" && depth > 1) return `${className}(${preview.length})`;
    if (!preview || depth > 1) return className;

    switch (preview.kind) {
        case "Error":
            return `${preview.name}: ${preview.message}`;
        case "DOMNode": {
            const attributes = Object.entries(preview.attributes ?? {})
                .map(([name, value]) => ` ${name}="${value}"`)
                .join("");
            return preview.nodeName ? `<${preview.nodeName}${attributes}>` : className;
        }
        case "ArrayLike": {
            const items = (preview.items ?? []).map(item => formatGrip(item, depth + 1).text);
            const more = preview.length > items.length ? ", …" : "";
            return `${className}(${preview.length}) [${items.join(", ")}${more}]`;
        }
        case "Object": {
            const properties = Object.entries(preview.ownProperties ?? {}).map(
                ([name, descriptor]) => `${name}: ${formatGrip(descriptor.value, depth + 1).text}`
            );
            const more = (preview.ownPropertiesLength ?? properties.length) > properties.length ? ", …" : "";
            const prefix = className === "Object" ? "" : `${className} `;
            return `${prefix}{${properties.join(", ")}${more}}`;
        }
        default:
            return className;
    }
}

function valueSpan(grip, depth = 0) {
    const { text, kind } = formatGrip(grip, depth);
    const span = document.createElement("span");
    span.textContent = text;
    if (kind) span.className = `value-${kind}`;
    // An object opens to show its properties, asked for when it opens.
    if (grip && typeof grip === "object" && grip.type === "object" && grip.objectId && grip.class !== "Function") {
        const wrapper = document.createElement("span");
        wrapper.className = "expandable";
        span.classList.add("preview");
        wrapper.append(span);
        span.addEventListener("click", event => {
            event.stopPropagation();
            toggleObject(wrapper, grip.objectId, grip.pause);
        });
        return wrapper;
    }
    return span;
}

// A property's value as the browser sends it ({type, value, class, objectId, grip}), as a grip to show. An object of the
// paused debugger (pause) is asked for in its scope.
function gripOfValue(value, pause = false) {
    switch (value?.type) {
        case "object":
            return { type: "object", class: value.class, objectId: value.objectId, pause, ...(value.grip ?? {}) };
        case "string":
        case "number":
        case "boolean":
            return value.value;
        case "bigint":
            return { type: "BigInt", text: value.value };
        case "null":
            return null;
        default:
            return { type: "undefined" };
    }
}

const pendingProperties = new Map(); // object ID → the element waiting for its properties

function toggleObject(wrapper, objectId, pause = false) {
    const open = wrapper.classList.toggle("open");
    let list = wrapper.querySelector(":scope > .properties");
    if (!open) {
        if (list) list.hidden = true;
        return;
    }
    if (list) {
        list.hidden = false;
        return;
    }
    list = document.createElement("span");
    list.className = "properties";
    list.textContent = "…";
    wrapper.append(list);
    pendingProperties.set(objectId, { list, pause });
    ladybird.sendMessage("properties", pause ? { objectId, pause: true } : objectId);
}

function showProperties(data) {
    const pending = pendingProperties.get(data.objectId);
    if (!pending) return;
    const { list, pause } = pending;
    pendingProperties.delete(data.objectId);
    list.replaceChildren();
    if (data.error) {
        list.textContent = data.error;
        return;
    }
    const line = (name, value, inherited = false) => {
        const row = document.createElement("div");
        const label = document.createElement("span");
        label.className = inherited ? "property-name inherited" : "property-name";
        label.textContent = `${name}: `;
        row.append(label, value);
        list.append(row);
    };
    for (const property of data.properties) {
        if (property.value) line(property.name, valueSpan(gripOfValue(property.value, pause), 1));
        else line(property.name, Object.assign(document.createElement("span"), { className: "value-null", textContent: "(getter)" }));
    }
    if (data.prototype && data.prototype.type === "object") line("[[Prototype]]", valueSpan(gripOfValue(data.prototype, pause), 2), true);
}

function frameText(frame) {
    const file = frame.file ?? "unknown";
    const where = `${file}:${frame.line ?? 0}:${frame.column ?? 0}`;
    return frame.function ? `${frame.function} (${where})` : where;
}

function sourceLabel(frame) {
    if (!frame?.file) return "";
    const name = frame.file.split(/[/?#]/).filter(Boolean).pop() ?? frame.file;
    return `${name}:${frame.line ?? 0}`;
}

let groupDepth = 0;

// The kinds of messages to show, and how many of each there are.
const LEVELS = ["error", "warn", "info", "log", "debug"];
const shownLevels = new Set(LEVELS);
const counts = Object.fromEntries(LEVELS.map(level => [level, 0]));
const levelOf = className => {
    if (className === "error" || className === "assert") return "error";
    if (LEVELS.includes(className)) return className;
    return ["input", "result", "navigation"].includes(className) ? null : "log";
};

function updateCounts() {
    for (const chip of document.querySelectorAll("#levels .chip")) {
        const count = counts[chip.dataset.level];
        chip.querySelector(".count").textContent = count ? String(count) : "";
    }
    const errors = document.querySelector("#badge-errors");
    const warnings = document.querySelector("#badge-warnings");
    errors.hidden = counts.error === 0;
    errors.textContent = String(counts.error);
    warnings.hidden = counts.warn === 0;
    warnings.textContent = String(counts.warn);
}

for (const chip of document.querySelectorAll("#levels .chip")) {
    chip.addEventListener("click", () => {
        const level = chip.dataset.level;
        const shown = !shownLevels.has(level);
        if (shown) shownLevels.add(level);
        else shownLevels.delete(level);
        chip.setAttribute("aria-pressed", shown ? "true" : "false");
        messages.querySelectorAll(".message").forEach(applyFilter);
    });
}

function addRow(className, build, source = "") {
    empty.hidden = true;
    const row = document.createElement("div");
    row.className = `message ${className}`;
    const level = levelOf(className);
    if (level) {
        row.dataset.level = level;
        counts[level]++;
        updateCounts();
    }
    row.style.paddingLeft = `${10 + groupDepth * 16}px`;
    const text = document.createElement("span");
    text.className = "text";
    build(text);
    row.append(text);
    if (source) {
        const label = document.createElement("span");
        label.className = "source";
        label.textContent = source;
        row.append(label);
    }
    applyFilter(row);
    // Stays at the bottom while the user hasn't scrolled up.
    const atBottom = messages.scrollHeight - messages.scrollTop - messages.clientHeight < 24;
    messages.append(row);
    if (atBottom) messages.scrollTop = messages.scrollHeight;
    return row;
}

function appendStack(text, stack) {
    for (const frame of stack ?? []) {
        const line = document.createElement("div");
        line.className = "stack";
        line.textContent = frameText(frame);
        text.append(line);
    }
}

function showConsoleMessage(message) {
    switch (message.kind) {
        case "log": {
            addRow(
                message.level,
                text => {
                    message.arguments.forEach((argument, index) => {
                        if (index) text.append(" ");
                        text.append(valueSpan(argument));
                    });
                },
                sourceLabel(message.location)
            );
            if (message.level === "group" || message.level === "groupCollapsed") groupDepth++;
            break;
        }
        case "error":
            addRow(
                "error",
                text => {
                    text.append(`${message.inPromise ? "Uncaught (in promise) " : "Uncaught "}${message.name}: ${message.message}`);
                    appendStack(text, message.stack);
                },
                sourceLabel(message.stack?.[0])
            );
            break;
        case "trace":
            addRow(
                "log",
                text => {
                    text.append(message.label ? `console.trace: ${message.label}` : "console.trace()");
                    appendStack(text, message.stack);
                },
                sourceLabel(message.stack?.[0])
            );
            break;
        case "groupEnd":
            groupDepth = Math.max(0, groupDepth - 1);
            break;
    }
}

function applyFilter(row) {
    const query = filter.value.trim().toLowerCase();
    const levelHidden = row.dataset.level !== undefined && !shownLevels.has(row.dataset.level);
    row.classList.toggle("hidden", levelHidden || (query !== "" && !row.textContent.toLowerCase().includes(query)));
}

filter.addEventListener("input", () => messages.querySelectorAll(".message").forEach(applyFilter));

function clearConsole() {
    messages.querySelectorAll(".message").forEach(row => row.remove());
    groupDepth = 0;
    empty.hidden = false;
    for (const level of LEVELS) counts[level] = 0;
    updateCounts();
}

document.querySelector("#clear").addEventListener("click", clearConsole);
const preserveLog = document.querySelector("#preserve-log");

function run(source) {
    if (!source.trim()) return;
    history.push(source);
    historyIndex = history.length;
    addRow("input", text => {
        const prefix = document.createElement("span");
        prefix.className = "prefix";
        prefix.textContent = "› ";
        text.append(prefix, source);
    });
    // An input that is an object literal would run as a block, so it is run as an expression, as other browsers do.
    const trimmed = source.trim();
    const isObjectLiteral = trimmed.startsWith("{") && trimmed.endsWith("}") && !trimmed.endsWith(";}");
    ladybird.sendMessage("evaluate", isObjectLiteral ? `(${source})` : source);
}

// Completion: the page's names that fit what is typed, in a list above the input.
const completions = document.querySelector("#completions");
let completionTimer = null;
let completionMatches = [];
let completionIndex = 0;
let completionProp = "";

function hideCompletions() {
    completions.hidden = true;
    completionMatches = [];
}

function showCompletions() {
    completions.replaceChildren(
        ...completionMatches.map((match, index) => {
            const item = document.createElement("div");
            item.textContent = match;
            item.setAttribute("role", "option");
            if (index === completionIndex) item.className = "active";
            item.addEventListener("mousedown", event => {
                event.preventDefault();
                completionIndex = index;
                acceptCompletion();
            });
            return item;
        })
    );
    completions.hidden = completionMatches.length === 0;
    completions.children[completionIndex]?.scrollIntoView({ block: "nearest" });
}

function acceptCompletion() {
    const match = completionMatches[completionIndex];
    if (match === undefined) return;
    input.value = input.value.slice(0, input.value.length - completionProp.length) + match;
    hideCompletions();
}

input.addEventListener("input", () => {
    clearTimeout(completionTimer);
    const value = input.value;
    // Only while a name is being typed; the page is asked once typing pauses.
    if (!/[\w$.]$/.test(value)) {
        hideCompletions();
        return;
    }
    completionTimer = setTimeout(() => ladybird.sendMessage("complete", value), 80);
});

input.addEventListener("blur", hideCompletions);

input.addEventListener("keydown", event => {
    if (completionMatches.length && !completions.hidden) {
        if (event.key === "ArrowDown" || event.key === "ArrowUp") {
            event.preventDefault();
            const count = completionMatches.length;
            completionIndex = (completionIndex + (event.key === "ArrowDown" ? 1 : count - 1)) % count;
            showCompletions();
            return;
        }
        if (event.key === "Tab" || (event.key === "Enter" && completionMatches[completionIndex] !== completionProp)) {
            event.preventDefault();
            acceptCompletion();
            return;
        }
        if (event.key === "Escape") {
            event.preventDefault();
            hideCompletions();
            return;
        }
    }
    if (event.key === "Enter") {
        hideCompletions();
        event.preventDefault();
        run(input.value);
        input.value = "";
    } else if (event.key === "ArrowUp" && historyIndex > 0) {
        event.preventDefault();
        input.value = history[--historyIndex];
    } else if (event.key === "ArrowDown" && historyIndex < history.length) {
        event.preventDefault();
        historyIndex++;
        input.value = history[historyIndex] ?? "";
    } else if (event.key === "l" && event.ctrlKey) {
        event.preventDefault();
        document.querySelector("#clear").click();
    }
});

document.addEventListener("WebUIMessage", event => {
    const { name, data } = event.detail;
    if (name === "consoleMessage") {
        showConsoleMessage(data);
    } else if (name === "properties") {
        showProperties(data);
    } else if (name === "completions") {
        if (data.input !== input.value || !data.matches) {
            if (data.input === input.value) hideCompletions();
            return;
        }
        completionProp = data.matchProp ?? "";
        completionMatches = data.matches.slice(0, 200);
        completionIndex = 0;
        showCompletions();
    } else if (name === "navigationStarted") {
        // A new page starts a new console, unless the log is kept.
        if (!preserveLog.checked) clearConsole();
        addRow("navigation", text => text.append(`Navigated to ${data}`));
        status.textContent = data;
    } else if (name === "evaluated") {
        addRow(data.error ? "error" : "result", text => {
            const prefix = document.createElement("span");
            prefix.className = "prefix";
            prefix.textContent = "‹ ";
            text.append(prefix);
            if (data.error) {
                text.append(data.error);
                return;
            }
            const value = data.value;
            if (value.type === "object") text.append(valueSpan({ type: "object", class: value.class, objectId: value.objectId, ...value.grip }, 1));
            else if (value.type === "string") text.append(valueSpan(value.value, 1));
            else if (value.type === "bigint") text.append(valueSpan({ type: "BigInt", text: value.value }));
            else if ("value" in value) text.append(valueSpan(value.value));
            else text.append(valueSpan({ type: value.type === "null" ? "null" : "undefined" }));
        });
    } else if (name === "attached") {
        status.textContent = data.url;
        for (const choice of dockChoices) choice.checked = choice.value === data.dock;
        input.focus();
    } else if (name === "attachFailed") {
        status.textContent = data;
        input.disabled = true;
    }
});

// The panels: one shows at a time. Others hear of it through "devtools-panel" events, and can ask for one with a
// "devtools-show-panel" event.
// Where DevTools dock (left, bottom, right); the browser remembers it for every tab.
const dockChoices = [...document.querySelectorAll('input[name="dock"]')];
for (const choice of dockChoices) choice.addEventListener("change", () => ladybird.sendMessage("setDock", choice.value));

const panelChoices = [...document.querySelectorAll('input[name="panel"]')];
function showPanel(name) {
    for (const choice of panelChoices) choice.checked = choice.value === name;
    // Each panel is #<name>-panel, and its tools in the toolbar have the class <name>-only.
    // NB: The console in the drawer stays shown below the other panels.
    document.querySelectorAll("#main-area > .panel").forEach(panel => (panel.hidden = panel.id !== `${name}-panel`));
    document.querySelectorAll("[data-panel-tools]").forEach(tools => (tools.hidden = tools.dataset.panelTools !== name));
    document.dispatchEvent(new CustomEvent("devtools-panel", { detail: name }));
    if (name === "console") input.focus();
}
for (const choice of panelChoices) choice.addEventListener("change", () => showPanel(choice.value));
document.addEventListener("devtools-show-panel", event => showPanel(event.detail));

document.addEventListener("WebUILoaded", () => {
    ladybird.sendMessage("attach", tabId);
});

// For the other panels, which show values the same way (the debugger's scopes).
export { valueSpan, gripOfValue };
