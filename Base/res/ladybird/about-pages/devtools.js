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
    return span;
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

function addRow(className, build, source = "") {
    empty.hidden = true;
    const row = document.createElement("div");
    row.className = `message ${className}`;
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
    row.classList.toggle("hidden", query !== "" && !row.textContent.toLowerCase().includes(query));
}

filter.addEventListener("input", () => messages.querySelectorAll(".message").forEach(applyFilter));

document.querySelector("#clear").addEventListener("click", () => {
    messages.querySelectorAll(".message").forEach(row => row.remove());
    groupDepth = 0;
    empty.hidden = false;
});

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

input.addEventListener("keydown", event => {
    if (event.key === "Enter") {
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
            if (value.type === "object") text.append(valueSpan({ type: "object", class: value.class, ...value.grip }, 1));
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
    document.querySelectorAll(".panel").forEach(panel => (panel.hidden = panel.id !== `${name}-panel`));
    document.querySelectorAll("[data-panel-tools]").forEach(tools => (tools.hidden = tools.dataset.panelTools !== name));
    document.dispatchEvent(new CustomEvent("devtools-panel", { detail: name }));
    if (name === "console") input.focus();
}
for (const choice of panelChoices) choice.addEventListener("change", () => showPanel(choice.value));
document.addEventListener("devtools-show-panel", event => showPanel(event.detail));

document.addEventListener("WebUILoaded", () => {
    ladybird.sendMessage("attach", tabId);
});
