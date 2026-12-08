// personal: Settings → Spelling. The switch, and where Roqu checks with Hunspell's dictionaries (Linux, Windows), which
// languages: the installed dictionaries to tick, and more to download.
// NB: The download button stays enabled (a disabled control greys its row's label); without a choice it does nothing.
const spellingToggle = document.querySelector("#spelling-toggle");
const spellingDescription = document.querySelector("#spelling-description");
const languagesSection = document.querySelector("#spelling-languages-section");
const dictionaryList = document.querySelector("#spelling-dictionaries");
const downloadSelect = document.querySelector("#spelling-download-select");
const downloadButton = document.querySelector("#spelling-download");
const folder = document.querySelector("#spelling-folder");
const rowTemplate = document.querySelector("#filter-list-row");

const displayNames = new Intl.DisplayNames(["en"], { type: "language" });
const languageName = language => {
    try {
        return displayNames.of(language) ?? language;
    } catch {
        return language;
    }
};
const byName = (a, b) => languageName(a).localeCompare(languageName(b));

let checkedLanguages = [];

function dictionaryRow(language, description, { checked = false, disabled = false, removable = false } = {}) {
    const row = rowTemplate.content.firstElementChild.cloneNode(true);
    const toggle = row.querySelector("input");
    toggle.id = `spelling-language-${language}`;
    toggle.checked = checked;
    toggle.disabled = disabled;
    row.querySelector("label").htmlFor = toggle.id;
    row.querySelector(".label").textContent = languageName(language);
    row.querySelector(".description").textContent = description;
    toggle.addEventListener("change", () => {
        const languages = checkedLanguages.filter(other => other !== language);
        if (toggle.checked) languages.push(language);
        ladybird.sendMessage("setSpellingLanguages", languages);
    });
    const remove = row.querySelector("button");
    if (removable) {
        remove.setAttribute("aria-label", `Remove the dictionary for ${languageName(language)}`);
        remove.addEventListener("click", () => {
            if (window.confirm(`Remove the dictionary for ${languageName(language)}?`))
                ladybird.sendMessage("removeDictionary", language);
        });
    } else {
        remove.remove();
    }
    return row;
}

function loadSpelling(state) {
    spellingToggle.checked = state.enabled;
    languagesSection.hidden = state.system;
    if (state.system) {
        spellingDescription.textContent =
            "Misspelled words in text fields get a red wavy line. Roqu Browser uses your system's spell checker, with the languages set in your system's settings.";
        return;
    }

    checkedLanguages = state.languages;
    folder.textContent = state.folder;

    const rows = [...state.installed]
        .sort((a, b) => byName(a.language, b.language))
        .map(dictionary =>
            dictionaryRow(dictionary.language, dictionary.own ? "Downloaded" : "From your system", {
                checked: state.languages.includes(dictionary.language),
                removable: dictionary.own,
            })
        );
    for (const language of state.downloading)
        rows.push(dictionaryRow(language, "Downloading…", { disabled: true }));
    if (rows.length === 0) {
        const empty = document.createElement("p");
        empty.className = "description";
        empty.textContent = "There are no dictionaries yet. Add a language below.";
        rows.push(empty);
    }
    dictionaryList.replaceChildren(...rows);

    const placeholder = new Option("Choose a language…", "");
    const options = [...state.downloadable].sort(byName).map(language => new Option(languageName(language), language));
    downloadSelect.replaceChildren(placeholder, ...options);
}

spellingToggle.addEventListener("change", () => ladybird.sendMessage("setSpellChecking", spellingToggle.checked));
downloadButton.addEventListener("click", () => {
    if (!downloadSelect.value) return;
    ladybird.sendMessage("downloadDictionary", downloadSelect.value);
});

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name === "loadSpelling") {
        loadSpelling(event.detail.data);
    } else if (event.detail.name === "spellingFailed") {
        window.alert(event.detail.data);
    }
});

document.addEventListener("WebUILoaded", () => {
    ladybird.sendMessage("loadSpelling");
});
