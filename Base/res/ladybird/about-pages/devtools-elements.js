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
// Where to select after new HTML replaced an element: the parent and the index the element had among its children.
let pendingPosition = null;
// A tree from before an edit doesn't have its node yet; the selection waits for a couple of trees at most.
let pendingTrees = 0;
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
    // NB: A tree from before the change doesn't have the node yet; the next one, after the page's change, will.
    if (pendingPosition !== null) {
        const parent = nodes.get(pendingPosition.parentId)?.node;
        const child = parent ? shownChildren(parent)[pendingPosition.index] : null;
        if (child && child.id !== pendingPosition.oldId) {
            pendingPosition = null;
            select(child.id, { reveal: true });
        }
    } else if (pendingSelection !== null && nodes.has(pendingSelection)) {
        const id = pendingSelection;
        pendingSelection = null;
        select(id, { reveal: true });
    }
    if (--pendingTrees <= 0) {
        pendingSelection = null;
        pendingPosition = null;
    }
}

function span(className, text) {
    const element = document.createElement("span");
    element.className = className;
    element.textContent = text;
    return element;
}

// The parts of an open tag carry what a double click edits: the tag's name, or an attribute (by its name).
function openTag(node, row) {
    const tagName = span("tag", `<${node.name.toLowerCase()}`);
    tagName.dataset.edit = "tag";
    row.append(tagName);
    for (const [name, value] of Object.entries(node.attributes ?? {})) {
        const attribute = document.createElement("span");
        attribute.dataset.edit = "attribute";
        attribute.dataset.name = name;
        attribute.append(span("attribute-name", name));
        if (value !== "") attribute.append("=", span("attribute-value", `"${truncate(value, MAX_ATTRIBUTE_LENGTH)}"`));
        row.append(" ", attribute);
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
    if (!closing && searchMatchSet.has(node.id)) row.classList.add("match");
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
        case "text": {
            const text = span("dom-text", `"${truncate(node.text.trim(), MAX_TEXT_LENGTH)}"`);
            text.dataset.edit = "text";
            row.append(text);
            break;
        }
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
    updateBreadcrumbs();
    ladybird.sendMessage("selectNode", { id, browserStyles: browserStyles.checked });
}

// The path from <html> to the selected element; a click selects one of them.
const breadcrumbs = document.querySelector("#breadcrumbs");
function updateBreadcrumbs() {
    const path = [];
    for (let entry = nodes.get(selectedId); entry; entry = entry.parent ? nodes.get(entry.parent.id) : null) {
        if (entry.node.type === "element") path.unshift(entry.node);
    }
    breadcrumbs.replaceChildren(
        ...path.map(node => {
            const button = document.createElement("button");
            button.className = node.id === selectedId ? "current" : "";
            button.append(span("tag", node.name.toLowerCase()));
            const id = node.attributes?.id;
            if (id) button.append(span("crumb-id", `#${id}`));
            const classes = (node.attributes?.class ?? "").split(/\s+/).filter(Boolean).slice(0, 3);
            if (classes.length) button.append(span("crumb-class", classes.map(name => `.${name}`).join("")));
            button.addEventListener("click", () => select(node.id, { reveal: true }));
            return button;
        })
    );
    breadcrumbs.querySelector(".current")?.scrollIntoView({ inline: "nearest" });
}

const browserStyles = document.querySelector("#browser-styles");
browserStyles.addEventListener("change", () => {
    if (selectedId !== null) select(selectedId);
});

// Find in elements: tag names, attributes and texts that hold what is typed; Enter goes to the next, Shift+Enter back.
const domSearch = document.querySelector("#dom-search");
const domSearchCount = document.querySelector("#dom-search-count");
let searchMatches = [];
let searchMatchSet = new Set();
let searchIndex = -1;
let searchTimer = null;

function findMatches() {
    const query = domSearch.value.trim().toLowerCase();
    searchMatches = [];
    searchIndex = -1;
    if (query && tree) {
        const visit = node => {
            const haystack =
                node.type === "element"
                    ? `<${node.name} ${Object.entries(node.attributes ?? {}).map(([name, value]) => `${name}="${value}"`).join(" ")}>`
                    : (node.text ?? node.data ?? "");
            if (haystack.toLowerCase().includes(query)) searchMatches.push(node.id);
            for (const child of node.children ?? []) visit(child);
        };
        visit(tree);
    }
    searchMatchSet = new Set(searchMatches);
    domSearchCount.textContent = query ? `${searchMatches.length} found` : "";
    render();
}

function goToMatch(step) {
    if (!searchMatches.length) return;
    searchIndex = (searchIndex + step + searchMatches.length) % searchMatches.length;
    domSearchCount.textContent = `${searchIndex + 1} of ${searchMatches.length}`;
    select(searchMatches[searchIndex], { reveal: true });
}

domSearch.addEventListener("input", () => {
    clearTimeout(searchTimer);
    searchTimer = setTimeout(findMatches, 150);
});
domSearch.addEventListener("keydown", event => {
    if (event.key !== "Enter") return;
    event.preventDefault();
    clearTimeout(searchTimer);
    if (searchIndex === -1 && !searchMatches.length) findMatches();
    goToMatch(event.shiftKey ? -1 : 1);
});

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
    if (!row) return;
    const part = event.target.closest("[data-edit]");
    if (part && !row.dataset.closing) {
        editInPlace(Number(row.dataset.id), part);
        return;
    }
    if (row.querySelector(".twisty").textContent) toggle(Number(row.dataset.id));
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
    if (selectedId === null || event.target !== treeView) return;
    if (event.key === "Delete" || event.key === "Backspace") {
        event.preventDefault();
        edit("remove", selectedId);
        return;
    }
    if (event.key === "F2") {
        event.preventDefault();
        openHtmlEditor();
        return;
    }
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
    if (!Array.isArray(entries)) entries = [];
    // element.style always shows first, as in other browsers, so a style can be added to any element.
    if (!entries.some(entry => entry.rule?.type === 100)) entries = [{ rule: { type: 100, declarations: [] } }, ...entries];
    const blocks = entries.map(entry => {
        const rule = entry.rule ?? {};
        const block = document.createElement("div");
        block.className = "style-rule mono";
        if (entry.isSystem) block.classList.add("browser");
        if (rule.type === 100) {
            block.classList.add("inline-style");
            block.title = "Double click to edit the element's style";
            block.addEventListener("dblclick", () => editInlineStyle(block));
        }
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
            // A declaration of the page's own rule changes in the page's style sheet (double click).
            if (rule.type !== 100 && !entry.isSystem && rule.selectors?.length) {
                line.title = "Double click to change this declaration";
                line.addEventListener("dblclick", event => {
                    event.stopPropagation();
                    editDeclaration(line, rule, declaration);
                });
            }
            block.append(line);
        }
        block.append("}");
        return block;
    });
    styleRules.replaceChildren(...blocks);
}

// The element's style attribute, edited as one line of declarations; Enter applies, Escape leaves it.
function editInlineStyle(block) {
    if (selectedId === null) return;
    const id = selectedId;
    const current = nodes.get(id)?.node.attributes?.style ?? "";
    const input = Object.assign(document.createElement("input"), { type: "text", className: "inline-edit", value: current, spellcheck: false, placeholder: "color: red; margin: 0" });
    block.replaceChildren(span("selector", "element.style {"), input, "}");
    input.focus();
    let done = false;
    const finish = commit => {
        if (done) return;
        done = true;
        if (!commit || input.value === current) {
            select(id);
            return;
        }
        const attributes = input.value.trim() ? [{ name: "style", value: input.value.trim() }] : [];
        if (current === "") edit("addAttributes", id, { attributes });
        else edit("replaceAttribute", id, { name: "style", attributes });
    };
    input.addEventListener("keydown", event => {
        if (event.key === "Enter") finish(true);
        else if (event.key === "Escape") finish(false);
    });
    input.addEventListener("blur", () => finish(true));
}

// Changes a declaration of a rule in the page's style sheets, by running a small script in the page: the rule is
// found by its selector (and its sheet's URL), and its property set. Sheets of other origins can't be changed so.
function editDeclaration(line, rule, declaration) {
    const initial = `${declaration.name}: ${declaration.value}${declaration.priority ? ` !${declaration.priority}` : ""}`;
    const input = Object.assign(document.createElement("input"), { type: "text", className: "inline-edit", value: initial, spellcheck: false });
    line.replaceChildren(input);
    input.focus();
    input.select();
    let done = false;
    const finish = commit => {
        if (done) return;
        done = true;
        const text = input.value.trim().replace(/;$/, "");
        if (!commit || text === initial) {
            if (selectedId !== null) select(selectedId);
            return;
        }
        const colon = text.indexOf(":");
        const name = colon > 0 ? text.slice(0, colon).trim() : declaration.name;
        let value = colon > 0 ? text.slice(colon + 1).trim() : "";
        const important = /!important$/i.test(value);
        value = value.replace(/!important$/i, "").trim();
        const selector = rule.selectors.join(", ");
        const href = rule.ruleId?.url ?? null;
        const code = `(() => {
            const selector = ${JSON.stringify(selector)}, href = ${JSON.stringify(href)};
            const walk = list => {
                for (const rule of list) {
                    if (rule.selectorText === selector) {
                        if (${JSON.stringify(name)} !== ${JSON.stringify(declaration.name)}) rule.style.removeProperty(${JSON.stringify(declaration.name)});
                        if (${JSON.stringify(value)}) rule.style.setProperty(${JSON.stringify(name)}, ${JSON.stringify(value)}, ${important ? '"important"' : '""'});
                        else rule.style.removeProperty(${JSON.stringify(name)});
                        return true;
                    }
                    if (rule.cssRules && walk(rule.cssRules)) return true;
                }
                return false;
            };
            for (const sheet of document.styleSheets) {
                if (href && sheet.href !== href) continue;
                let rules;
                try { rules = sheet.cssRules; } catch { continue; }
                if (walk(rules)) return true;
            }
            return false;
        })()`;
        ladybird.sendMessage("evaluate", { code, tag: "editDeclaration" });
    };
    input.addEventListener("keydown", event => {
        if (event.key === "Enter") finish(true);
        else if (event.key === "Escape") finish(false);
    });
    input.addEventListener("blur", () => finish(true));
}

document.addEventListener("WebUIMessage", event => {
    const { name, data } = event.detail;
    if (name !== "evaluatedFor" || data.tag !== "editDeclaration") return;
    if (data.error || data.value?.value === false) showEditError(data.error ?? "The rule couldn't be changed (its style sheet may come from another site).");
    if (selectedId !== null) select(selectedId);
});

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

// Editing. The page answers each edit with the node it left, which is selected once the tree has come again.
const editStatus = document.querySelector("#edit-status");
const attributeForm = document.querySelector("#attribute-form");
const attributeInput = document.querySelector("#attribute-input");
const htmlEditor = document.querySelector("#html-editor");
const htmlInput = document.querySelector("#html-input");

// Undo: before a change, the HTML of the changed node's parent is kept, with where the parent is in the tree (by the
// index of each step from the document, as the parent's ID goes once its HTML is put back). Ctrl+Z puts it back.
const undoStack = [];
const MAX_UNDO = 50;
let pendingUndo = null; // { parentId, path, run }

function pathOf(id) {
    const path = [];
    for (let entry = nodes.get(id); entry?.parent; entry = nodes.get(entry.parent.id)) path.unshift(entry.parent.children.indexOf(entry.node));
    return path;
}

function nodeAt(path) {
    let node = tree;
    for (const index of path) node = node?.children?.[index];
    return node ?? null;
}

function edit(action, id, fields = {}) {
    editStatus.hidden = true;
    const send = () => ladybird.sendMessage("editNode", { action, id, ...fields });
    const parent = nodes.get(id)?.parent;
    // Reading HTML for the editor changes nothing; the root element's parent (the document) can't be put back.
    if (action === "getOuterHtml" || !parent || parent.type !== "element") {
        send();
        return;
    }
    pendingUndo = { parentId: parent.id, path: pathOf(parent.id), run: send };
    ladybird.sendMessage("editNode", { action: "getOuterHtml", id: parent.id });
}

function undo() {
    const entry = undoStack.pop();
    if (!entry) {
        showEditError("There is nothing to undo.");
        return;
    }
    const node = nodeAt(entry.path);
    if (!node) {
        showEditError("The element to undo in is gone.");
        return;
    }
    pendingPosition = { parentId: nodes.get(node.id)?.parent?.id, index: nodes.get(node.id)?.parent ? shownChildren(nodes.get(node.id).parent).findIndex(child => child.id === node.id) : 0, oldId: node.id };
    ladybird.sendMessage("editNode", { action: "setOuterHtml", id: node.id, value: entry.html });
}

document.addEventListener("keydown", event => {
    if (!visible || !(event.ctrlKey || event.metaKey) || event.key.toLowerCase() !== "z" || event.shiftKey) return;
    if (event.target instanceof HTMLInputElement || event.target instanceof HTMLTextAreaElement) return;
    event.preventDefault();
    undo();
});

// Attributes as typed in HTML (name="value" other='x' flag), read by the HTML parser as the page would read them.
function parseAttributes(text) {
    const element = new DOMParser().parseFromString(`<div ${text}></div>`, "text/html").body.firstElementChild;
    return element ? [...element.attributes].map(({ name, value }) => ({ name, value })) : [];
}

function editInPlace(id, part) {
    const entry = nodes.get(id);
    if (!entry) return;
    const { node } = entry;
    const kind = part.dataset.edit;
    let initial = "";
    if (kind === "tag") initial = node.name.toLowerCase();
    else if (kind === "text") initial = node.text;
    else {
        const value = node.attributes?.[part.dataset.name] ?? "";
        initial = value === "" ? part.dataset.name : `${part.dataset.name}="${value.replaceAll('"', "&quot;")}"`;
    }

    const input = document.createElement("input");
    input.type = "text";
    input.className = "inline-edit";
    input.spellcheck = false;
    input.value = initial;
    input.size = Math.min(Math.max(initial.length + 2, 12), 80);
    part.replaceWith(input);
    input.focus();
    input.select();

    let done = false;
    const finish = commit => {
        if (done) return;
        done = true;
        const value = input.value;
        if (!commit || value === initial) {
            render();
            treeView.focus();
            return;
        }
        if (kind === "tag") edit("setTag", id, { value: value.trim() });
        else if (kind === "text") edit("setText", id, { value });
        // An emptied attribute is removed; one that became several is replaced by all of them.
        else edit("replaceAttribute", id, { name: part.dataset.name, attributes: parseAttributes(value) });
        treeView.focus();
    };
    input.addEventListener("keydown", event => {
        event.stopPropagation();
        if (event.key === "Enter") {
            event.preventDefault();
            finish(true);
        } else if (event.key === "Escape") {
            event.preventDefault();
            finish(false);
        }
    });
    input.addEventListener("blur", () => finish(true));
    input.addEventListener("dblclick", event => event.stopPropagation());
}

function openHtmlEditor() {
    if (selectedId === null || nodes.get(selectedId)?.node.type !== "element") return;
    attributeForm.hidden = true;
    htmlEditor.hidden = false;
    htmlEditor.dataset.id = selectedId;
    htmlInput.value = "";
    htmlInput.placeholder = "Loading…";
    edit("getOuterHtml", selectedId);
}

function closeEditors() {
    htmlEditor.hidden = true;
    attributeForm.hidden = true;
}

document.querySelector("#edit-html").addEventListener("click", openHtmlEditor);
document.querySelector("#html-cancel").addEventListener("click", closeEditors);
htmlEditor.addEventListener("submit", event => {
    event.preventDefault();
    const id = Number(htmlEditor.dataset.id);
    const parent = nodes.get(id)?.parent;
    pendingPosition = parent ? { parentId: parent.id, index: shownChildren(parent).findIndex(child => child.id === id), oldId: id } : null;
    edit("setOuterHtml", id, { value: htmlInput.value });
    closeEditors();
});
htmlInput.addEventListener("keydown", event => {
    // Ctrl+Enter applies, as in other browsers; Escape leaves the HTML as it was.
    if (event.key === "Enter" && event.ctrlKey) {
        event.preventDefault();
        htmlEditor.requestSubmit();
    } else if (event.key === "Escape") {
        event.preventDefault();
        closeEditors();
    }
});

document.querySelector("#add-attribute").addEventListener("click", () => {
    htmlEditor.hidden = true;
    attributeForm.hidden = false;
    attributeInput.value = "";
    attributeInput.focus();
});
attributeForm.addEventListener("submit", event => {
    event.preventDefault();
    const attributes = parseAttributes(attributeInput.value);
    if (selectedId !== null && attributes.length) edit("addAttributes", selectedId, { attributes });
    closeEditors();
});
attributeInput.addEventListener("keydown", event => {
    if (event.key === "Escape") closeEditors();
});

document.querySelector("#duplicate-node").addEventListener("click", () => {
    if (selectedId !== null) edit("clone", selectedId);
});
document.querySelector("#delete-node").addEventListener("click", () => {
    if (selectedId !== null) edit("remove", selectedId);
});

document.addEventListener("WebUIMessage", event => {
    const { name, data } = event.detail;
    if (name === "outerHtml") {
        if (pendingUndo && pendingUndo.parentId === data.id) {
            const { path, run } = pendingUndo;
            pendingUndo = null;
            if (!data.error) {
                undoStack.push({ path, html: data.html });
                if (undoStack.length > MAX_UNDO) undoStack.shift();
            }
            run();
            return;
        }
        if (Number(htmlEditor.dataset.id) !== data.id) return;
        htmlInput.placeholder = "";
        if (data.error) {
            closeEditors();
            showEditError(data.error);
            return;
        }
        htmlInput.value = data.html;
        htmlInput.focus();
    } else if (name === "nodeEdited") {
        if (data.error) {
            showEditError(data.error);
            return;
        }
        closeEditors();
        // The node the edit left (for a removal, the one before it) is selected once the tree shows the change. New HTML
        // leaves other nodes than the one it replaced, so those are found by where it was.
        if (data.action !== "setOuterHtml") pendingSelection = data.id;
        pendingTrees = 2;
        refresh();
    }
});

function showEditError(error) {
    editStatus.textContent = `The page didn't take the change: ${error}`;
    editStatus.hidden = false;
}

