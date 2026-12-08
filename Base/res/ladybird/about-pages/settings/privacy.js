import { getByteFormatter } from "../../utils.js";
import { registerDialogDeepLink } from "./dialog-deep-link.js";

const byteFormatter = getByteFormatter(unit => {
    return {
        unitDisplay: unit === "byte" ? "long" : "short",
        maximumFractionDigits: 1,
    };
});

const browsingDataSettings = document.querySelector("#browsing-data-settings");
const browsingDataSettingsClose = document.querySelector("#browsing-data-settings-close");
const browsingDataSettingsDialog = document.querySelector("#browsing-data-settings-dialog");
const browsingDataTotalSize = document.querySelector("#browsing-data-total-size");

const clearBrowsingDataCachedFiles = document.querySelector("#clear-browsing-data-cached-files");
const clearBrowsingDataCachedFilesSize = document.querySelector("#clear-browsing-data-cached-files-size");
const clearBrowsingDataDownloadHistory = document.querySelector("#clear-browsing-data-download-history");
const clearBrowsingDataHistory = document.querySelector("#clear-browsing-data-history");
const clearBrowsingDataRemoveData = document.querySelector("#clear-browsing-data-remove-data");
const clearBrowsingDataSiteData = document.querySelector("#clear-browsing-data-site-data");
const clearBrowsingDataSiteDataSize = document.querySelector("#clear-browsing-data-site-data-size");
const clearBrowsingDataTimeRange = document.querySelector("#clear-browsing-data-time-range");

const globalPrivacyControlToggle = document.querySelector("#global-privacy-control-toggle");

const passkeysDescription = document.querySelector("#passkeys-description");
const passkeysList = document.querySelector("#passkeys-list");
const passkeysShow = document.querySelector("#passkeys-show");

function loadSettings(settings) {
    if (Object.hasOwn(settings, "globalPrivacyControl")) {
        globalPrivacyControlToggle.checked = settings.globalPrivacyControl;
    }
}

function updateBrowsingDataSizes(sizes) {
    const totalSize = sizes.totalCacheSize + sizes.totalSiteDataSize;

    browsingDataTotalSize.innerText = `Your browsing data is currently using ${byteFormatter.formatBytes(totalSize)} of disk space`;

    clearBrowsingDataCachedFilesSize.innerText = ` (remove ${byteFormatter.formatBytes(sizes.cacheSizeSinceRequestedTime)})`;
    clearBrowsingDataSiteDataSize.innerText = ` (remove ${byteFormatter.formatBytes(sizes.siteDataSizeSinceRequestedTime)})`;
}

function computeTimeRange() {
    const now = Temporal.Now.zonedDateTimeISO();

    switch (clearBrowsingDataTimeRange.value) {
        case "lastHour":
            return now.subtract({ hours: 1 });
        case "last4Hours":
            return now.subtract({ hours: 4 });
        case "today":
            return now.startOfDay();
        case "all":
            return null;
        default:
            console.error(`Unrecognized time range: ${clearBrowsingDataTimeRange.value}`);
            return now;
    }
}

function estimateBrowsingDataSizes() {
    const since = computeTimeRange();

    ladybird.sendMessage("estimateBrowsingDataSizes", {
        since: since?.epochMilliseconds,
    });
}

registerDialogDeepLink({
    hash: "clearBrowsingData",
    tab: "privacy",
    dialog: browsingDataSettingsDialog,
    onOpen: estimateBrowsingDataSizes,
});

browsingDataSettings.addEventListener("click", () => {
    location.hash = "clearBrowsingData";
});

browsingDataSettingsClose.addEventListener("click", () => {
    browsingDataSettingsDialog.close();
});

clearBrowsingDataTimeRange.addEventListener("change", () => {
    estimateBrowsingDataSizes();
});

function setRemoveDataEnabledState() {
    clearBrowsingDataRemoveData.disabled =
        !clearBrowsingDataCachedFiles.checked &&
        !clearBrowsingDataHistory.checked &&
        !clearBrowsingDataDownloadHistory.checked &&
        !clearBrowsingDataSiteData.checked;
}

clearBrowsingDataCachedFiles.addEventListener("change", setRemoveDataEnabledState);
clearBrowsingDataHistory.addEventListener("change", setRemoveDataEnabledState);
clearBrowsingDataDownloadHistory.addEventListener("change", setRemoveDataEnabledState);
clearBrowsingDataSiteData.addEventListener("change", setRemoveDataEnabledState);

clearBrowsingDataRemoveData.addEventListener("click", () => {
    const since = computeTimeRange();

    ladybird.sendMessage("clearBrowsingData", {
        since: since?.epochMilliseconds,
        cachedFiles: clearBrowsingDataCachedFiles.checked,
        history: clearBrowsingDataHistory.checked,
        downloadHistory: clearBrowsingDataDownloadHistory.checked,
        siteData: clearBrowsingDataSiteData.checked,
    });

    browsingDataSettingsDialog.close();
});

// NB: The list is loaded only when the user asks for it, as the platform can ask the user before it gives the passkeys.
passkeysShow.addEventListener("click", () => {
    ladybird.sendMessage("loadPasskeys");
});

const dateFormatter = new Intl.DateTimeFormat(undefined, { dateStyle: "medium" });

function updatePasskeys(data) {
    passkeysList.replaceChildren();
    if (!data.available) {
        passkeysDescription.textContent = "Roqu Browser cannot keep passkeys on this device yet.";
        passkeysShow.disabled = true;
        return;
    }
    // NB: The control stays after a read that failed, so that the user can try again.
    if (data.failed) {
        const failure = document.createElement("p");
        failure.className = "card-group description";
        failure.textContent = "Roqu Browser could not read the passkeys on this device. Try again.";
        passkeysList.appendChild(failure);
        return;
    }
    passkeysShow.hidden = true;

    if (data.passkeys.length === 0) {
        const empty = document.createElement("p");
        empty.className = "card-group description";
        empty.textContent = "There are no passkeys in Roqu Browser.";
        passkeysList.appendChild(empty);
        return;
    }

    for (const passkey of data.passkeys) {
        const row = document.createElement("div");
        row.className = "card-group inline-container control-row";

        const label = document.createElement("label");
        label.textContent = passkey.site;
        const account = document.createElement("p");
        account.className = "description";
        account.textContent = passkey.account || "No account name";
        label.appendChild(account);

        const dates = [];
        if (Object.hasOwn(passkey, "created")) {
            dates.push(`Created ${dateFormatter.format(new Date(passkey.created))}`);
        }
        if (Object.hasOwn(passkey, "lastUsed")) {
            dates.push(`Last used ${dateFormatter.format(new Date(passkey.lastUsed))}`);
        }
        if (dates.length > 0) {
            const usage = document.createElement("p");
            usage.className = "description";
            usage.textContent = dates.join(" · ");
            label.appendChild(usage);
        }

        const remove = document.createElement("button");
        remove.className = "secondary-button";
        remove.textContent = "Remove";
        const name = passkey.account ? `${passkey.account} on ${passkey.site}` : passkey.site;
        remove.setAttribute("aria-label", `Remove the passkey for ${name}`);
        remove.addEventListener("click", () => {
            if (!window.confirm(`Remove the passkey for ${name}? You can then no longer sign in with it.`)) {
                return;
            }
            ladybird.sendMessage("removePasskey", passkey.id);
        });

        row.append(label, remove);
        passkeysList.appendChild(row);
    }
}

// personal: the saved logins. The page gets sites and usernames; a password only for the row that asks for it, once the
// user has unlocked them with their login password. Copying puts the password on the clipboard in the browser, so it
// never comes here.
const savedLoginsDescription = document.querySelector("#saved-logins-description");
const savedLoginsShow = document.querySelector("#saved-logins-show");
const savedLoginsSearchRow = document.querySelector("#saved-logins-search-row");
const savedLoginsSearch = document.querySelector("#saved-logins-search");
const savedLoginsList = document.querySelector("#saved-logins-list");
const unlockDialog = document.querySelector("#saved-logins-unlock-dialog");
const unlockForm = document.querySelector("#saved-logins-unlock-form");
const unlockPassword = document.querySelector("#saved-logins-unlock-password");
const unlockButton = document.querySelector("#saved-logins-unlock");
const unlockStatus = document.querySelector("#saved-logins-unlock-status");
const editDialog = document.querySelector("#saved-login-edit-dialog");
const editForm = document.querySelector("#saved-login-edit-form");
const editTitle = document.querySelector("#saved-login-edit-title");
const editUsername = document.querySelector("#saved-login-edit-username");
const editPassword = document.querySelector("#saved-login-edit-password");
const savedLoginsActions = document.querySelector("#saved-logins-actions");
const savedLoginsExport = document.querySelector("#saved-logins-export");
const addDialog = document.querySelector("#saved-login-add-dialog");
const addForm = document.querySelector("#saved-login-add-form");
const addSite = document.querySelector("#saved-login-add-site");
const addUsername = document.querySelector("#saved-login-add-username");
const addPassword = document.querySelector("#saved-login-add-password");

// How long a shown password stays visible.
const SHOWN_PASSWORD_DURATION_MS = 30000;
const HIDDEN_PASSWORD = "••••••••";

const savedLoginRows = new Map();
const savedLoginKey = login => JSON.stringify([login.origin, login.username]);
let pendingSavedLoginRequest = null;
// "password": the page asks for the login password; "system": the system's own prompt asks; "none": no way to unlock.
let savedLoginsUnlockMethod = "none";
let editedLogin = null;

const requestSavedLoginPassword = (login, action) =>
    ladybird.sendMessage("requestSavedLoginPassword", { origin: login.origin, username: login.username, action });

savedLoginsShow.addEventListener("click", () => ladybird.sendMessage("loadSavedLogins"));

function filterSavedLogins() {
    const query = savedLoginsSearch.value.trim().toLowerCase();
    for (const { row, login } of savedLoginRows.values()) {
        row.hidden = query !== "" && !`${login.host} ${login.username}`.toLowerCase().includes(query);
    }
}
savedLoginsSearch.addEventListener("input", filterSavedLogins);

function updateSavedLogins(data) {
    savedLoginsList.replaceChildren();
    savedLoginRows.clear();
    if (data.failed) {
        const failure = document.createElement("p");
        failure.className = "card-group description";
        failure.textContent = `Roqu Browser could not read the saved passwords: ${data.failed}. Try again.`;
        savedLoginsList.appendChild(failure);
        return;
    }
    savedLoginsShow.hidden = true;
    savedLoginsActions.hidden = false;
    savedLoginsUnlockMethod = data.unlockMethod;
    const canUnlock = data.unlockMethod !== "none";
    savedLoginsExport.disabled = !canUnlock || data.logins.length === 0;
    savedLoginsSearchRow.hidden = data.logins.length === 0;
    if (data.unlockMethod === "system") {
        savedLoginsDescription.textContent =
            "Roqu Browser keeps the passwords it saves in your system's keychain. Showing, copying, changing or exporting them asks you to confirm it's you.";
    } else if (!canUnlock) {
        savedLoginsDescription.textContent =
            "Roqu Browser can't check your login password on this system, so it can't show, copy, change or export passwords here.";
    }
    if (data.logins.length === 0) {
        const empty = document.createElement("p");
        empty.className = "card-group description";
        empty.textContent = "There are no saved passwords in Roqu Browser.";
        savedLoginsList.appendChild(empty);
        return;
    }

    for (const login of data.logins) {
        const row = document.createElement("div");
        row.className = "card-group inline-container control-row";

        const label = document.createElement("label");
        label.textContent = login.host;
        const account = document.createElement("p");
        account.className = "description";
        account.textContent = login.username || "No username";
        const password = document.createElement("p");
        password.className = "description";
        password.textContent = HIDDEN_PASSWORD;
        label.append(account, password);

        const button = (text, ariaLabel, onClick) => {
            const element = document.createElement("button");
            element.className = "secondary-button";
            element.textContent = text;
            element.setAttribute("aria-label", ariaLabel);
            element.disabled = !canUnlock && text !== "Remove";
            element.addEventListener("click", onClick);
            return element;
        };
        const name = login.username ? `${login.username} on ${login.host}` : login.host;
        const show = button("Show", `Show the password for ${name}`, () => {
            if (show.textContent === "Hide") {
                hidePassword();
                return;
            }
            requestSavedLoginPassword(login, "show");
        });
        const copy = button("Copy", `Copy the password for ${name}`, () => requestSavedLoginPassword(login, "copy"));
        const edit = button("Edit", `Edit the login for ${name}`, () => requestSavedLoginPassword(login, "edit"));
        const remove = button("Remove", `Remove the login for ${name}`, () => {
            if (window.confirm(`Remove the saved password for ${name}?`)) {
                ladybird.sendMessage("deleteSavedLogin", { origin: login.origin, username: login.username });
            }
        });

        let hideTimer = null;
        const hidePassword = () => {
            clearTimeout(hideTimer);
            password.textContent = HIDDEN_PASSWORD;
            show.textContent = "Show";
        };
        const showPassword = value => {
            password.textContent = value;
            show.textContent = "Hide";
            clearTimeout(hideTimer);
            hideTimer = setTimeout(hidePassword, SHOWN_PASSWORD_DURATION_MS);
        };

        const buttons = document.createElement("span");
        buttons.className = "saved-login-buttons";
        buttons.append(show, copy, edit, remove);
        row.append(label, buttons);
        savedLoginsList.appendChild(row);
        savedLoginRows.set(savedLoginKey(login), { row, login, showPassword, copy });
    }
    filterSavedLogins();
}

function receiveSavedLoginPassword(data) {
    const entry = savedLoginRows.get(savedLoginKey(data));
    if (!entry) return;
    if (data.action === "show") {
        entry.showPassword(data.password);
    } else if (data.action === "copy") {
        entry.copy.textContent = "Copied";
        setTimeout(() => (entry.copy.textContent = "Copy"), 2000);
    } else if (data.action === "edit") {
        editedLogin = entry.login;
        editTitle.textContent = `Edit login for ${entry.login.host}`;
        editUsername.value = data.username;
        editPassword.value = data.password;
        editDialog.showModal();
    }
}

unlockForm.addEventListener("submit", event => {
    event.preventDefault();
    if (!unlockPassword.value) return;
    ladybird.sendMessage("unlockSavedLogins", { password: unlockPassword.value, request: pendingSavedLoginRequest });
    unlockPassword.value = "";
    unlockButton.disabled = true;
    unlockStatus.textContent = "Checking…";
});
document.querySelector("#saved-logins-unlock-close").addEventListener("click", () => unlockDialog.close());
unlockDialog.addEventListener("close", () => {
    unlockPassword.value = "";
    pendingSavedLoginRequest = null;
});

editForm.addEventListener("submit", event => {
    event.preventDefault();
    if (!editedLogin || !editPassword.value) return;
    ladybird.sendMessage("updateSavedLogin", {
        origin: editedLogin.origin,
        username: editedLogin.username,
        newUsername: editUsername.value,
        newPassword: editPassword.value,
    });
    editDialog.close();
});
document.querySelector("#saved-login-edit-close").addEventListener("click", () => editDialog.close());
editDialog.addEventListener("close", () => {
    editPassword.value = "";
    editedLogin = null;
});

document.querySelector("#saved-logins-add").addEventListener("click", () => {
    addDialog.showModal();
    addSite.focus();
});
addForm.addEventListener("submit", event => {
    event.preventDefault();
    if (!addSite.value.trim() || !addPassword.value) return;
    ladybird.sendMessage("addSavedLogin", { site: addSite.value, username: addUsername.value, password: addPassword.value });
});
document.querySelector("#saved-login-add-close").addEventListener("click", () => addDialog.close());
addDialog.addEventListener("close", () => addForm.reset());

savedLoginsExport.addEventListener("click", () => {
    const warning =
        "Export all saved passwords to a CSV file in your Downloads folder?\n\n" +
        "The file isn't encrypted: anyone who can open it can read every password. Delete it once you have imported it.";
    if (window.confirm(warning)) ladybird.sendMessage("exportSavedLogins");
});

globalPrivacyControlToggle.addEventListener("change", () => {
    ladybird.sendMessage("setGlobalPrivacyControl", globalPrivacyControlToggle.checked);
});

document.addEventListener("WebUILoaded", estimateBrowsingDataSizes);

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name === "loadSettings") {
        loadSettings(event.detail.data);
    } else if (event.detail.name === "estimatedBrowsingDataSizes") {
        updateBrowsingDataSizes(event.detail.data);
    } else if (event.detail.name === "clearedBrowsingData") {
        estimateBrowsingDataSizes();
    } else if (event.detail.name === "loadPasskeys") {
        updatePasskeys(event.detail.data);
    } else if (event.detail.name === "passkeyRemovalFailed") {
        window.alert("Roqu Browser could not remove the passkey. It is still on this device.");
    } else if (event.detail.name === "loadSavedLogins") {
        updateSavedLogins(event.detail.data);
    } else if (event.detail.name === "savedLoginsLocked" && savedLoginsUnlockMethod === "system") {
        ladybird.sendMessage("unlockSavedLogins", { request: event.detail.data });
    } else if (event.detail.name === "savedLoginsLocked") {
        pendingSavedLoginRequest = event.detail.data;
        unlockStatus.textContent = "";
        unlockButton.disabled = false;
        unlockDialog.showModal();
        unlockPassword.focus();
    } else if (event.detail.name === "savedLoginsUnlockFailed" && savedLoginsUnlockMethod === "system") {
        // The user said no in the system's prompt, which said so itself.
    } else if (event.detail.name === "savedLoginsUnlockFailed") {
        unlockButton.disabled = false;
        unlockStatus.textContent = "That's not your login password. Try again.";
        unlockPassword.focus();
    } else if (event.detail.name === "savedLoginsUnlocked") {
        unlockDialog.close();
    } else if (event.detail.name === "savedLoginPassword") {
        receiveSavedLoginPassword(event.detail.data);
    } else if (event.detail.name === "savedLoginAdded") {
        addDialog.close();
    } else if (event.detail.name === "savedLoginsExported") {
        window.alert(`The passwords are in ${event.detail.data}.\n\nDelete the file once you have imported it.`);
    } else if (event.detail.name === "savedLoginFailed") {
        window.alert(event.detail.data);
    }
});
