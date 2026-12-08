// personal: Roqu's DevTools, the Elements panel: the page's DOM tree, the selected element's box, the CSS rules that
// apply to it and its computed style, highlighting in the page, and picking an element there.
const treeView = document.querySelector("#dom-tree");
const pickButton = document.querySelector("#pick");
const noNode = document.querySelector("#no-node");
const nodeDetails = document.querySelector("#node-details");
const boxModel = document.querySelector("#box-model");
const styleRules = document.querySelector("#style-rules");
const computedStyle = document.querySelector("#computed-style");
const computedFilter = document.querySelector("#computed-filter");

// The tree as the browser sends it: {id, type, name, attributes, children, text, data, visible, display …}.
let tree = null;
const nodes = new Map(); // id → { node, parent }
const expanded = new Set();
let selectedId = null;
let pendingSelection = null;
let visible = false;
let picking = false;
let computed = {};

const MAX_ATTRIBUTE_LENGTH = 120;
const MAX_TEXT_LENGTH = 200;

const truncate = (text, length) => (text.length > length ? `${text.slice(0, length)}…` : text);
const isBlankText = node => node.type === "text" && !node.text.trim();
const shownChildren = node => (node.children ?? []).filter(child => !isBlankText(child));

function index(node, parent) {
    nodes.set(node.id, { node, parent });
    for (const child of node.children ?? []) index(child, node);
}

function setTree(newTree) {
    const firstTree = tree === null;
    tree = newTree;
    nodes.clear();
    index(tree, null);
    // At first, the way down to <body> is open.
    if (firstTree) {
        expanded.add(tree.id);
        const html = shownChildren(tree).find(child => child.type === "element");
        if (html) {
            expanded.add(html.id);
            const body = shownChildren(html).find(child => child.name?.toLowerCase() === "body");
            if (body) expanded.add(body.id);
        }
    }
    if (selectedId !== null && !nodes.has(selectedId)) selectedId = null;
    render();
    if (pendingSelection !== null) {
        const id = pendingSelection;
        pendingSelection = null;
        select(id, { reveal: true });
    }
}

function span(className, text) {
    const element = document.createElement("span");
    element.className = className;
    element.textContent = text;
    return element;
}

function openTag(node, row) {
    row.append(span("tag", `<${node.name.toLowerCase()}`));
    for (const [name, value] of Object.entries(node.attributes ?? {})) {
        row.append(" ", span("attribute-name", name));
        if (value !== "") row.append("=", span("attribute-value", `"${truncate(value, MAX_ATTRIBUTE_LENGTH)}"`));
    }
    row.append(span("tag", ">"));
}

function closeTag(node) {
    return span("tag", `</${node.name.toLowerCase()}>`);
}

// An element whose only child is a short text shows it on its own line, as other browsers do.
function inlineText(node) {
    // A pseudo-element (::marker of a list item, ::before …) doesn't keep the text from showing inline.
    const children = shownChildren(node).filter(child => child.type !== "pseudo-element");
    if (children.length !== 1 || children[0].type !== "text") return null;
    const text = children[0].text.trim();
    return text.length <= 80 && !text.includes("\n") ? text : null;
}

function makeRow(node, depth, { closing = false } = {}) {
    const row = document.createElement("div");
    row.className = "dom-row";
    row.dataset.id = node.id;
    row.setAttribute("role", "treeitem");
    row.style.paddingLeft = `${depth * 14}px`;
    if (node.id === selectedId && !closing) row.classList.add("selected");
    if (node.type === "element" && node.visible === false) row.classList.add("invisible-node");

    const twisty = span("twisty", "");
    row.append(twisty);
    if (closing) {
        row.dataset.closing = "true";
        row.append(closeTag(node));
        return row;
    }

    const children = shownChildren(node);
    const text = node.type === "element" ? inlineText(node) : null;
    const expandable = children.length > 0 && text === null;
    if (expandable) {
        twisty.textContent = expanded.has(node.id) ? "▾" : "▸";
        row.setAttribute("aria-expanded", expanded.has(node.id) ? "true" : "false");
    }

    switch (node.type) {
        case "element":
            openTag(node, row);
            if (text !== null) row.append(text, closeTag(node));
            else if (expandable && !expanded.has(node.id)) row.append(span("dom-meta", "…"), closeTag(node));
            else if (!expandable) row.append(closeTag(node));
            break;
        case "text":
            row.append(span("dom-text", `"${truncate(node.text.trim(), MAX_TEXT_LENGTH)}"`));
            break;
        case "comment":
            row.append(span("dom-comment", `<!--${truncate(node.data ?? "", MAX_TEXT_LENGTH)}-->`));
            break;
        case "pseudo-element":
            row.append(span("dom-meta", node.name));
            break;
        case "shadow-root":
            row.append(span("dom-meta", `#shadow-root (${node.mode ?? "open"})`));
            break;
        case "document":
            row.append(span("dom-meta", node.name === "#document" ? "#document" : node.name));
            break;
        default:
            // The doctype comes without a type, as the document's child.
            if (!node.type && nodes.get(node.id)?.parent?.type === "document") row.append(span("dom-meta", `<!DOCTYPE ${node.name}>`));
            else row.append(span("dom-meta", node.name ?? node.type));
    }
    return row;
}

// Only what is open is built, so a page with a huge DOM stays quick.
function appendRows(fragment, node, depth) {
    fragment.append(makeRow(node, depth));
    const text = node.type === "element" ? inlineText(node) : null;
    if (!expanded.has(node.id) || text !== null) return;
    const children = shownChildren(node);
    if (children.length === 0) return;
    for (const child of children) appendRows(fragment, child, depth + 1);
    if (node.type === "element") fragment.append(makeRow(node, depth, { closing: true }));
}

function render() {
    const scrollTop = treeView.scrollTop;
    const fragment = document.createDocumentFragment();
    if (tree) {
        // The document itself isn't a row; its children are the top.
        for (const child of shownChildren(tree)) appendRows(fragment, child, 0);
    }
    treeView.replaceChildren(fragment);
    treeView.scrollTop = scrollTop;
}

function rowOf(id) {
    return treeView.querySelector(`.dom-row[data-id="${id}"]:not([data-closing])`);
}

function reveal(id) {
    for (let entry = nodes.get(id); entry?.parent; entry = nodes.get(entry.parent.id)) expanded.add(entry.parent.id);
}

function select(id, { reveal: shouldReveal = false } = {}) {
    if (!nodes.has(id)) return;
    selectedId = id;
    if (shouldReveal) reveal(id);
    render();
    rowOf(id)?.scrollIntoView({ block: "nearest" });
    const { node } = nodes.get(id);
    if (node.type !== "element") {
        showDetails(false);
        return;
    }
    showDetails(true);
    boxModel.replaceChildren();
    styleRules.replaceChildren();
    computedStyle.replaceChildren();
    ladybird.sendMessage("selectNode", id);
}

function showDetails(shown) {
    nodeDetails.hidden = !shown;
    noNode.hidden = shown;
}

function toggle(id) {
    if (expanded.has(id)) expanded.delete(id);
    else expanded.add(id);
    render();
}

treeView.addEventListener("click", event => {
    const row = event.target.closest(".dom-row");
    if (!row) return;
    const id = Number(row.dataset.id);
    if (event.target.classList.contains("twisty") && event.target.textContent) {
        toggle(id);
        return;
    }
    select(id);
});

treeView.addEventListener("dblclick", event => {
    const row = event.target.closest(".dom-row");
    if (row && row.querySelector(".twisty").textContent) toggle(Number(row.dataset.id));
});

let highlightedId = null;
treeView.addEventListener("mouseover", event => {
    const row = event.target.closest(".dom-row");
    const id = row ? Number(row.dataset.id) : null;
    if (id === highlightedId || (id !== null && nodes.get(id)?.node.type !== "element")) return;
    highlightedId = id;
    ladybird.sendMessage("highlightNode", id);
});
treeView.addEventListener("mouseleave", () => {
    highlightedId = null;
    ladybird.sendMessage("highlightNode", null);
});

// ↑ and ↓ move through the shown rows, → opens, ← closes or goes to the parent.
treeView.addEventListener("keydown", event => {
    if (selectedId === null) return;
    const rows = [...treeView.querySelectorAll(".dom-row:not([data-closing])")];
    const position = rows.findIndex(row => Number(row.dataset.id) === selectedId);
    const expandable = rows[position]?.querySelector(".twisty").textContent !== "";
    let target = null;
    if (event.key === "ArrowDown") target = rows[position + 1];
    else if (event.key === "ArrowUp") target = rows[position - 1];
    else if (event.key === "ArrowRight" && expandable && !expanded.has(selectedId)) {
        toggle(selectedId);
    } else if (event.key === "ArrowLeft") {
        if (expandable && expanded.has(selectedId)) toggle(selectedId);
        else {
            const parent = nodes.get(selectedId)?.parent;
            if (parent && parent.type !== "document") target = rowOf(parent.id);
        }
    } else return;
    event.preventDefault();
    if (target) select(Number(target.dataset.id));
});

function setPicking(active) {
    picking = active;
    pickButton.setAttribute("aria-pressed", active ? "true" : "false");
    pickButton.classList.toggle("primary-button", active);
    pickButton.classList.toggle("secondary-button", !active);
}

pickButton.addEventListener("click", () => {
    ladybird.sendMessage(picking ? "stopNodePicker" : "startNodePicker");
    setPicking(!picking);
});

// The box: margin, border, padding around the content, each side's size in CSS pixels.
function showBox(layout) {
    if (!layout || layout.width === undefined) {
        boxModel.replaceChildren(span("description", "This element has no box."));
        return;
    }
    const round = value => String(Math.round(value * 100) / 100);
    const layer = (className, label, sides, inner) => {
        const box = document.createElement("div");
        box.className = `box ${className}`;
        if (label) box.append(span("box-label", label));
        for (const [side, value] of Object.entries(sides)) box.append(span(`box-side box-${side}`, round(value)));
        box.append(inner);
        return box;
    };
    const sides = prefix => ({
        top: layout[`${prefix}-top${prefix === "border" ? "-width" : ""}`] ?? 0,
        right: layout[`${prefix}-right${prefix === "border" ? "-width" : ""}`] ?? 0,
        bottom: layout[`${prefix}-bottom${prefix === "border" ? "-width" : ""}`] ?? 0,
        left: layout[`${prefix}-left${prefix === "border" ? "-width" : ""}`] ?? 0,
    });
    const content = document.createElement("div");
    content.className = "box content";
    content.textContent = `${round(layout.width)} × ${round(layout.height)}`;
    boxModel.replaceChildren(
        layer("margin", "margin", sides("margin"), layer("border", "border", sides("border"), layer("padding", "padding", sides("padding"), content)))
    );
}

function ruleSource(rule) {
    const identifier = rule.ruleId;
    if (!identifier) return rule.type === 100 ? "style attribute" : "";
    if (identifier.url) return identifier.url.split(/[/?#]/).filter(Boolean).pop() ?? identifier.url;
    return identifier.type === "UserAgent" ? "browser" : (identifier.type ?? "");
}

function showRules(entries) {
    if (!Array.isArray(entries) || entries.length === 0) {
        styleRules.replaceChildren(span("description", "No rules apply to this element."));
        return;
    }
    const blocks = entries.map(entry => {
        const rule = entry.rule ?? {};
        const block = document.createElement("div");
        block.className = "style-rule mono";
        const source = ruleSource(rule);
        if (source) block.append(span("rule-source", source));
        const selectors = rule.type === 100 ? "element.style" : (rule.selectors ?? []).join(", ");
        const inherited = entry.inheritedNodeId !== undefined ? "inherited · " : "";
        block.append(span("selector", `${inherited}${selectors} {`));
        for (const declaration of rule.declarations ?? []) {
            const line = document.createElement("div");
            line.className = "declaration";
            if (declaration.isValid === false) line.classList.add("invalid");
            const important = declaration.priority ? ` !${declaration.priority}` : "";
            line.append(span("attribute-name", declaration.name), ": ", `${declaration.value}${important};`);
            block.append(line);
        }
        block.append("}");
        return block;
    });
    styleRules.replaceChildren(...blocks);
}

function showComputed() {
    const query = computedFilter.value.trim().toLowerCase();
    const rows = Object.entries(computed)
        .filter(([name, value]) => !query || name.includes(query) || String(value).toLowerCase().includes(query))
        // Prefixed properties (-webkit-…) come last, as other browsers list them.
        .sort(([a], [b]) => (a.startsWith("-") - b.startsWith("-")) || a.localeCompare(b))
        .map(([name, value]) => {
            const row = document.createElement("div");
            row.className = "computed-row mono";
            row.append(span("name", name), span("value", String(value)));
            return row;
        });
    computedStyle.replaceChildren(...rows);
}

computedFilter.addEventListener("input", showComputed);

let refreshPending = false;
function refresh() {
    if (!visible) {
        refreshPending = true;
        return;
    }
    refreshPending = false;
    ladybird.sendMessage("loadDomTree");
}

document.addEventListener("devtools-panel", event => {
    const shown = event.detail === "elements";
    if (shown === visible) return;
    visible = shown;
    ladybird.sendMessage("watchDom", shown);
    if (shown) {
        refresh();
        treeView.focus();
    } else if (picking) {
        ladybird.sendMessage("stopNodePicker");
        setPicking(false);
    }
});

document.addEventListener("WebUIMessage", event => {
    const { name, data } = event.detail;
    if (name === "domTree") {
        setTree(data);
    } else if (name === "domTreeFailed") {
        treeView.replaceChildren(span("description", data));
    } else if (name === "domChanged") {
        refresh();
    } else if (name === "nodeProperties") {
        if (data.type === "layout") showBox(data.properties);
        else if (data.type === "rules") showRules(data.properties);
        else if (data.type === "computed") {
            computed = data.properties ?? {};
            showComputed();
        }
    } else if (name === "nodePicker") {
        if (data.type === "hovered" && data.nodeId !== undefined && nodes.has(data.nodeId)) {
            reveal(data.nodeId);
            render();
            rowOf(data.nodeId)?.scrollIntoView({ block: "nearest" });
        } else if (data.type === "picked" && data.nodeId !== undefined) {
            setPicking(false);
            select(data.nodeId, { reveal: true });
        } else if (data.type === "canceled") {
            setPicking(false);
        }
    } else if (name === "inspectElement") {
        // "Inspect Element" in the page's context menu: the Elements panel, with that element.
        pendingSelection = data;
        document.dispatchEvent(new CustomEvent("devtools-show-panel", { detail: "elements" }));
        if (tree && nodes.has(data)) {
            pendingSelection = null;
            select(data, { reveal: true });
        } else if (tree) {
            // An element newer than the tree shown.
            refresh();
        }
    }
});
