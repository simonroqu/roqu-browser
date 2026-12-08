// personal: Roqu's DevTools, the Storage panel: the page's cookies, local and session storage, and IndexedDB, each to
// look through, edit (double click), add to, delete from and clear. A kind is loaded when it shows.
const kinds = [...document.querySelectorAll(".storage-kind")];
const table = document.querySelector("#storage-table");
const note = document.querySelector("#storage-note");
const filter = document.querySelector("#storage-filter");
const addButton = document.querySelector("#storage-add");
const deleteButton = document.querySelector("#storage-delete");
const clearButton = document.querySelector("#storage-clear");

let kind = "cookies";
let visible = false;
let items = [];
let selected = null; // index into items
let pageURL = null;

const status = document.querySelector("#status");
const pageHost = () => {
    try {
        return new URL(pageURL ?? status.textContent).hostname;
    } catch {
        return "";
    }
};

// A cookie is the page's if its domain is the page's host, or one the host is under (as the browser sends it).
function isPagesCookie(cookie) {
    const host = pageHost();
    const domain = cookie.domain.replace(/^\./, "");
    return host === domain || (!cookie.hostOnly && host.endsWith(`.${domain}`));
}

function load() {
    if (!visible) return;
    ladybird.sendMessage("loadStorage", kind);
}

function selectKind(newKind) {
    kind = newKind;
    selected = null;
    records = null;
    for (const button of kinds) button.classList.toggle("selected", button.dataset.kind === kind);
    const isTable = kind !== "indexeddb";
    addButton.hidden = !isTable;
    deleteButton.hidden = !isTable;
    clearButton.hidden = !isTable;
    table.replaceChildren();
    note.textContent = "Loading…";
    load();
}

for (const button of kinds) button.addEventListener("click", () => selectKind(button.dataset.kind));

function formatDate(ms) {
    if (ms === null || ms === undefined) return "Session";
    return new Date(ms).toLocaleString();
}

const COOKIE_COLUMNS = [
    ["Name", cookie => cookie.name, "key"],
    ["Value", cookie => cookie.value],
    ["Domain", cookie => cookie.domain],
    ["Path", cookie => cookie.path],
    ["Expires", cookie => formatDate(cookie.expires)],
    ["Size", cookie => String(cookie.name.length + cookie.value.length)],
    ["HttpOnly", cookie => (cookie.httpOnly ? "✓" : ""), "flag"],
    ["Secure", cookie => (cookie.secure ? "✓" : ""), "flag"],
    ["SameSite", cookie => cookie.sameSite],
];

function render() {
    if (kind === "indexeddb") {
        renderJSON();
        return;
    }
    const query = filter.value.trim().toLowerCase();
    const columns = kind === "cookies" ? COOKIE_COLUMNS : [["Key", item => item[0], "key"], ["Value", item => item[1]]];
    const element = document.createElement("table");
    const head = element.createTHead().insertRow();
    for (const [title] of columns) {
        const cell = document.createElement("th");
        cell.textContent = title;
        head.append(cell);
    }
    const body = element.createTBody();
    let shown = 0;
    items.forEach((item, index) => {
        const texts = columns.map(([, value]) => value(item));
        if (query && !texts.some(text => text.toLowerCase().includes(query))) return;
        shown++;
        const row = body.insertRow();
        row.dataset.index = index;
        if (index === selected) row.classList.add("selected");
        columns.forEach(([title, , className], column) => {
            const cell = row.insertCell();
            cell.textContent = texts[column];
            cell.title = texts[column];
            cell.dataset.column = title;
            if (className) cell.className = className;
        });
    });
    table.replaceChildren(element);
    table.classList.toggle("cookies", kind === "cookies");
    const what = kind === "cookies" ? "cookies" : "entries";
    note.textContent = `${shown}${shown !== items.length ? ` of ${items.length}` : ""} ${what}${kind === "cookies" ? ` for ${pageHost()}` : ""}`;
}

// IndexedDB: the page's databases with their object stores (the browser names each as a JSON path [database, store]);
// a store's records show below as a table, 50 at a time.
let records = null; // { host, path, rows, total }

function renderJSON() {
    const container = document.createElement("div");
    container.className = "json-tree";
    const databases = new Map(); // "host database" → { host, name, stores }
    for (const [host, paths] of Object.entries(items ?? {})) {
        for (const path of paths) {
            let parts;
            try {
                parts = JSON.parse(path);
            } catch {
                continue;
            }
            const key = `${host} ${parts[0]}`;
            if (!databases.has(key)) databases.set(key, { host, name: parts[0], stores: [] });
            if (parts[1] !== undefined) databases.get(key).stores.push({ name: parts[1], path });
        }
    }
    if (databases.size === 0) {
        note.textContent = "This page has no IndexedDB databases.";
        table.replaceChildren();
        return;
    }
    for (const database of databases.values()) {
        const details = document.createElement("details");
        details.open = true;
        const summary = document.createElement("summary");
        summary.append(Object.assign(document.createElement("span"), { className: "json-key", textContent: database.name }), ` · ${database.host}`);
        details.append(summary);
        for (const store of database.stores) {
            const button = Object.assign(document.createElement("button"), { className: "storage-kind", textContent: store.name });
            button.classList.toggle("selected", records?.path === store.path);
            button.addEventListener("click", () => {
                records = { host: database.host, path: store.path, rows: [], total: 0 };
                ladybird.sendMessage("loadStorage", { host: database.host, path: store.path, offset: 0 });
            });
            details.append(button);
        }
        container.append(details);
    }
    if (records) container.append(recordsTable());
    note.textContent = records ? `${records.rows.length} of ${records.total} records` : "Choose an object store to see its records.";
    table.replaceChildren(container);
}

function recordsTable() {
    const element = document.createElement("table");
    const head = element.createTHead().insertRow();
    for (const title of ["Key", "Value"]) head.append(Object.assign(document.createElement("th"), { textContent: title }));
    const body = element.createTBody();
    for (const record of records.rows) {
        const row = body.insertRow();
        const key = row.insertCell();
        key.className = "key";
        key.textContent = typeof record.name === "string" ? record.name : JSON.stringify(record.name);
        const value = row.insertCell();
        value.textContent = typeof record.value === "string" ? record.value : JSON.stringify(record.value);
        value.title = value.textContent;
    }
    const wrapper = document.createElement("div");
    wrapper.append(element);
    if (records.rows.length < records.total) {
        const more = Object.assign(document.createElement("button"), { className: "secondary-button", textContent: "Load more" });
        more.addEventListener("click", () => ladybird.sendMessage("loadStorage", { host: records.host, path: records.path, offset: records.rows.length }));
        wrapper.append(more);
    }
    return wrapper;
}

table.addEventListener("click", event => {
    const row = event.target.closest("tbody tr");
    if (!row) return;
    selected = Number(row.dataset.index);
    table.querySelectorAll("tr.selected").forEach(other => other.classList.remove("selected"));
    row.classList.add("selected");
});

function editStorage(fields) {
    ladybird.sendMessage("editStorage", { kind, ...fields });
}

// Double click edits a cell: a cookie's name or value, or an entry's key or value.
table.addEventListener("dblclick", event => {
    const cell = event.target.closest("td");
    const row = cell?.closest("tr");
    if (!cell || !row) return;
    const column = cell.dataset.column;
    const item = items[Number(row.dataset.index)];
    if (kind === "cookies" && !["Name", "Value", "Path"].includes(column)) return;
    const initial = cell.textContent;
    const input = Object.assign(document.createElement("input"), { type: "text", className: "inline-edit", value: initial, spellcheck: false });
    cell.replaceChildren(input);
    input.focus();
    input.select();
    let done = false;
    const finish = commit => {
        if (done) return;
        done = true;
        if (!commit || input.value === initial) {
            render();
            return;
        }
        if (kind === "cookies") {
            const changed = { ...item, [column.toLowerCase()]: input.value };
            editStorage({ action: "setCookie", old: item, cookie: changed });
        } else if (column === "Key") {
            editStorage({ action: "removeItem", key: item[0] });
            editStorage({ action: "setItem", key: input.value, value: item[1] });
        } else {
            editStorage({ action: "setItem", key: item[0], value: input.value });
        }
    };
    input.addEventListener("keydown", keyEvent => {
        if (keyEvent.key === "Enter") finish(true);
        else if (keyEvent.key === "Escape") finish(false);
    });
    input.addEventListener("blur", () => finish(true));
});

// Add: a new row whose name (or key) and value are typed in; Enter saves it.
addButton.addEventListener("click", () => {
    const body = table.querySelector("tbody");
    if (!body) return;
    const row = body.insertRow(0);
    const columns = kind === "cookies" ? COOKIE_COLUMNS.length : 2;
    const name = Object.assign(document.createElement("input"), { type: "text", className: "inline-edit", placeholder: kind === "cookies" ? "Name" : "Key", spellcheck: false });
    const value = Object.assign(document.createElement("input"), { type: "text", className: "inline-edit", placeholder: "Value", spellcheck: false });
    row.insertCell().append(name);
    row.insertCell().append(value);
    for (let i = 2; i < columns; i++) row.insertCell();
    name.focus();
    const save = () => {
        if (!name.value) return;
        if (kind === "cookies") {
            editStorage({ action: "setCookie", cookie: { name: name.value, value: value.value, domain: pageHost(), path: "/", hostOnly: true, sameSite: "Lax" } });
        } else {
            editStorage({ action: "setItem", key: name.value, value: value.value });
        }
    };
    for (const input of [name, value]) {
        input.addEventListener("keydown", event => {
            if (event.key === "Enter") save();
            else if (event.key === "Escape") render();
        });
    }
});

function deleteSelected() {
    if (selected === null || kind === "indexeddb") return;
    const item = items[selected];
    selected = null;
    if (kind === "cookies") editStorage({ action: "deleteCookies", cookies: [item] });
    else editStorage({ action: "removeItem", key: item[0] });
}

deleteButton.addEventListener("click", deleteSelected);
table.addEventListener("keydown", event => {
    if ((event.key === "Delete" || event.key === "Backspace") && event.target === table) deleteSelected();
});
table.tabIndex = 0;

clearButton.addEventListener("click", () => {
    if (kind === "cookies") editStorage({ action: "deleteCookies", cookies: items });
    else editStorage({ action: "clear" });
});

document.querySelector("#storage-refresh").addEventListener("click", load);
filter.addEventListener("input", render);

document.addEventListener("devtools-panel", event => {
    const shown = event.detail === "storage";
    if (shown === visible) return;
    visible = shown;
    if (shown) selectKind(kind);
});

document.addEventListener("WebUIMessage", event => {
    const { name, data } = event.detail;
    if (name === "attached") {
        pageURL = data.url;
    } else if (name === "navigationFinished") {
        pageURL = data.url;
        load();
    } else if (name === "storage") {
        if (data.kind !== kind) return;
        if (data.error) {
            items = kind === "indexeddb" ? {} : [];
            table.replaceChildren();
            note.textContent = `The page's storage couldn't be read: ${data.error}`;
            return;
        }
        items = kind === "cookies" ? data.items.filter(isPagesCookie) : data.items;
        if (selected !== null && selected >= (items.length ?? 0)) selected = null;
        render();
    } else if (name === "indexedDBRecords") {
        if (!records || data.path !== records.path) return;
        if (data.error) {
            note.textContent = `The records couldn't be read: ${data.error}`;
            return;
        }
        records.rows.push(...(data.result.data ?? []));
        records.total = data.result.total ?? records.rows.length;
        if (kind === "indexeddb") renderJSON();
    } else if (name === "storageEdited") {
        if (data.error) note.textContent = `The change didn't go through: ${data.error}`;
        load();
    }
});
