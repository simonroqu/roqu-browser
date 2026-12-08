// personal: Roqu's DevTools, the Accessibility panel: the page's accessibility tree (role, name, description), as
// assistive technology gets it. Hovering a node highlights its element in the page; "Show in Elements" goes there.
const treeView = document.querySelector("#a11y-tree");
const details = document.querySelector("#a11y-details");

let tree = null;
let visible = false;
let selected = null;
const expanded = new Set();

function span(className, text) {
    return Object.assign(document.createElement("span"), { className, textContent: text });
}

// Only what is open is built, as in the Elements panel.
function appendRows(fragment, node, depth) {
    const children = node.children ?? [];
    const row = document.createElement("div");
    row.className = "dom-row";
    row.style.paddingLeft = `${depth * 14}px`;
    row.dataset.id = node.id;
    if (node === selected) row.classList.add("selected");
    const twisty = span("twisty", children.length ? (expanded.has(node) ? "▾" : "▸") : "");
    twisty.addEventListener("click", event => {
        event.stopPropagation();
        if (expanded.has(node)) expanded.delete(node);
        else expanded.add(node);
        render();
    });
    row.append(twisty, span("a11y-role", node.role || node.type || "node"));
    if (node.name) row.append(" ", span("a11y-name", `"${node.name.length > 80 ? `${node.name.slice(0, 80)}…` : node.name}"`));
    if (node.description) row.append(" ", span("a11y-description", node.description));
    row.addEventListener("click", () => {
        selected = node;
        render();
        showDetails(node);
    });
    row.addEventListener("mouseenter", () => ladybird.sendMessage("highlightNode", node.id ?? null));
    fragment.append(row);
    if (expanded.has(node)) for (const child of children) appendRows(fragment, child, depth + 1);
}

function render() {
    const fragment = document.createDocumentFragment();
    if (tree) appendRows(fragment, tree, 0);
    treeView.replaceChildren(fragment);
}

function showDetails(node) {
    const list = document.createElement("dl");
    const add = (term, value) => {
        if (value === undefined || value === "") return;
        list.append(Object.assign(document.createElement("dt"), { textContent: term }), Object.assign(document.createElement("dd"), { textContent: String(value) }));
    };
    add("Role", node.role);
    add("Name", node.name);
    add("Description", node.description);
    add("Kind", node.type);
    add("Children", (node.children ?? []).length);
    const show = Object.assign(document.createElement("button"), { className: "secondary-button", textContent: "Show in Elements" });
    show.disabled = node.id === undefined;
    show.addEventListener("click", () => {
        // The Elements panel takes it as it takes "Inspect Element".
        document.dispatchEvent(new CustomEvent("WebUIMessage", { detail: { name: "inspectElement", data: node.id } }));
    });
    details.replaceChildren(list, show);
}

function load() {
    ladybird.sendMessage("loadAccessibility");
}

treeView.addEventListener("mouseleave", () => ladybird.sendMessage("highlightNode", null));
document.querySelector("#a11y-refresh").addEventListener("click", load);

document.addEventListener("devtools-panel", event => {
    const shown = event.detail === "accessibility";
    if (shown === visible) return;
    visible = shown;
    if (shown) load();
});

document.addEventListener("WebUIMessage", event => {
    const { name, data } = event.detail;
    if (name === "accessibilityTree") {
        const firstTree = tree === null;
        tree = data;
        // At first, the top three levels are open.
        if (firstTree) {
            const open = (node, depth) => {
                if (depth > 2) return;
                expanded.add(node);
                for (const child of node.children ?? []) open(child, depth + 1);
            };
            open(tree, 0);
        }
        render();
    } else if (name === "accessibilityFailed") {
        treeView.replaceChildren(span("description", data));
    } else if (name === "navigationFinished" && visible) {
        tree = null;
        expanded.clear();
        load();
    }
});
