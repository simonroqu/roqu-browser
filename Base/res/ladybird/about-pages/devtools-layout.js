// personal: Roqu's DevTools' layout: borders between panes to drag (each pane's size is remembered), and the console
// as a drawer below any other panel, which Esc opens and closes, as in other browsers.
const mainArea = document.querySelector("#main-area");
const drawer = document.querySelector("#drawer");
const drawerResizer = document.querySelector("#drawer-resizer");
const consolePanel = document.querySelector("#console-panel");

const MIN_SIZE = 120;
const storageKey = id => `roqu-devtools-size-${id}`;

function remember(id, size) {
    try {
        localStorage.setItem(storageKey(id), String(Math.round(size)));
    } catch {}
}

function remembered(id) {
    try {
        const value = Number(localStorage.getItem(storageKey(id)));
        return value > 0 ? value : null;
    } catch {
        return null;
    }
}

function applySize(target, horizontal, size) {
    if (horizontal) target.style.height = `${size}px`;
    else target.style.flex = `0 0 ${size}px`;
}

for (const resizer of document.querySelectorAll(".resizer")) {
    const id = resizer.dataset.resize;
    const target = document.getElementById(id);
    if (!target) continue;
    const horizontal = resizer.classList.contains("horizontal");
    // A pane after its border grows as the border moves back; one before it, as the border moves on.
    const after = horizontal || resizer.dataset.side === "after";
    const saved = remembered(id);
    if (saved) applySize(target, horizontal, saved);

    // A border of a pane that can hide (the request details) hides with it.
    if (resizer.dataset.follows) {
        const sync = () => (resizer.hidden = target.hidden);
        new MutationObserver(sync).observe(target, { attributes: true, attributeFilter: ["hidden"] });
        sync();
    }

    resizer.addEventListener("pointerdown", event => {
        event.preventDefault();
        resizer.setPointerCapture(event.pointerId);
        resizer.classList.add("dragging");
        const start = horizontal ? event.clientY : event.clientX;
        const startSize = horizontal ? target.getBoundingClientRect().height : target.getBoundingClientRect().width;
        const container = target.parentElement.getBoundingClientRect();
        const room = (horizontal ? document.body.clientHeight : container.width) - MIN_SIZE;
        let size = startSize;
        let frame = null;
        const move = moveEvent => {
            const delta = (horizontal ? moveEvent.clientY : moveEvent.clientX) - start;
            size = Math.max(MIN_SIZE, Math.min(room, after ? startSize - delta : startSize + delta));
            // At most once a frame, however fast the pointer moves.
            frame ??= requestAnimationFrame(() => {
                frame = null;
                applySize(target, horizontal, size);
            });
        };
        const end = () => {
            resizer.classList.remove("dragging");
            resizer.removeEventListener("pointermove", move);
            remember(id, size);
        };
        resizer.addEventListener("pointermove", move);
        resizer.addEventListener("pointerup", end, { once: true });
        resizer.addEventListener("pointercancel", end, { once: true });
    });
}

// The drawer: the console below the shown panel.
let currentPanel = "console";

function openDrawer() {
    if (currentPanel === "console" || !drawer.hidden) return;
    drawer.append(consolePanel);
    consolePanel.hidden = false;
    drawer.hidden = false;
    drawerResizer.hidden = false;
    document.querySelector("#input").focus();
}

function closeDrawer() {
    if (drawer.hidden) return;
    mainArea.prepend(consolePanel);
    consolePanel.hidden = currentPanel !== "console";
    drawer.hidden = true;
    drawerResizer.hidden = true;
}

document.addEventListener("devtools-panel", event => {
    currentPanel = event.detail;
    // The console as a panel of its own takes it out of the drawer.
    if (currentPanel === "console") closeDrawer();
});

document.addEventListener("keydown", event => {
    if (event.key !== "Escape" || event.defaultPrevented) return;
    // Escape in a field leaves the field's edit; it doesn't also open or close the drawer. The console's own input is
    // the exception, as in other browsers.
    const target = event.target;
    const isField = target instanceof HTMLTextAreaElement || (target instanceof HTMLInputElement && target.type !== "checkbox");
    if (isField && target.id !== "input") return;
    if (currentPanel === "console") return;
    event.preventDefault();
    if (drawer.hidden) openDrawer();
    else closeDrawer();
});
