/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/Function.h>
#include <AK/HashMap.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <LibRequests/Forward.h>
#include <LibWebView/Export.h>
#include <LibWebView/SpellChecker.h>

namespace WebView::FFI {

struct Speller;

}

namespace WebView {

// personal: Roqu's spell checker where the UI has none (Linux, Windows; macOS asks NSSpellChecker): Hunspell
// dictionaries of every language the user picked in Settings → Spelling, checked in Rust (spelling.rs).
class WEBVIEW_API DictionarySpellChecker final : public SpellChecker {
public:
    // The one the browser uses, if it uses this one.
    static DictionarySpellChecker* the();

    DictionarySpellChecker();
    virtual ~DictionarySpellChecker() override;

    struct Dictionary {
        String language;
        ByteString aff;
        ByteString dic;
        // In the profile (downloaded or added by the user), so Roqu may remove it; otherwise the system's.
        bool is_own { false };
    };
    Vector<Dictionary> installed_dictionaries() const;

    // The languages checked: those picked in Settings, or else those of the browser's website languages that have a
    // dictionary.
    Vector<String> languages_in_effect() const;

    // Reads the dictionaries again, after the languages or the installed dictionaries changed.
    void reload();

    // The languages Roqu can download a dictionary for (from wooorm/dictionaries, as LibreOffice and Firefox have them).
    static ReadonlySpan<StringView> downloadable_languages();
    bool is_downloading(StringView language) const { return m_downloads.contains(language); }
    // Downloads the dictionary into the profile; on_done gets an error message, or nothing.
    void download(String language, Function<void(Optional<String> error)> on_done);
    ErrorOr<void> remove_own(StringView language);

    static ByteString own_dictionaries_directory();

    virtual DocumentTag create_document_tag() override { return ++m_next_tag; }
    virtual void close_document_tag(DocumentTag) override;
    virtual void check(DocumentTag, Utf16String const& text, Function<void(Vector<Web::SpellingError>)> on_complete) override;
    virtual void guesses(DocumentTag, Utf16String const& word, Function<void(Vector<Utf16String>)> on_complete) override;
    virtual void ignore(DocumentTag, Utf16String const& word) override;
    virtual void learn(DocumentTag, Utf16String const& word) override;

private:
    struct Download;
    void load_if_needed();
    void fetch_next_file(NonnullRefPtr<Download>);

    FFI::Speller* m_speller { nullptr };
    bool m_loaded { false };
    DocumentTag m_next_tag { 0 };
    HashMap<String, NonnullRefPtr<Download>> m_downloads;
};

}
