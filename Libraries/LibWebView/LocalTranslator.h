/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/HashMap.h>
#include <AK/HashTable.h>
#include <LibCore/Forward.h>
#include <LibWebView/Export.h>
#include <LibWebView/Translator.h>

namespace WebView::FFI {

struct Translator;

}

namespace WebView {

// personal: Roqu's translator where the UI has none (Linux, Windows; macOS asks Apple's): Firefox's translation models,
// run on this computer in Rust (translation.rs). Each model is downloaded into the profile when the user asks for it.
class WEBVIEW_API LocalTranslator final : public Translator {
public:
    static bool is_supported();
    // The languages pages can be translated into, as BCP 47 tags.
    static Vector<String> languages();

    LocalTranslator();
    virtual ~LocalTranslator() override;

    virtual void detect_language(Web::TranslationLanguageSample const&, Function<void(Optional<String>)> on_complete) override;
    virtual void target_languages(String const& source_language, Vector<String> const& candidates, Function<void(Vector<TargetLanguage>)> on_complete) override;
    virtual SessionId create_session(String const& source_language, String const& target_language, bool prefer_higher_quality) override;
    virtual void choose_session_model_again(SessionId, bool) override { }
    virtual void close_session(SessionId) override;
    virtual void translate(SessionId, Web::TranslationUnit, Function<void(Optional<Vector<Web::TranslationRun>>)> on_complete) override;
    virtual void download_languages(String const& source_language, String const& target_language) override;
    virtual void open_language_download_settings() override { }

private:
    // A model that translates from one language to another, one of which is English.
    struct Leg {
        String source;
        String target;

        ByteString directory() const;
        bool is_installed() const;
        // The one that isn't English, by which the user knows the model.
        String const& language() const;
    };
    static Vector<Leg> legs(StringView source_language, StringView target_language);

    struct Download;
    void fetch_next_file(NonnullRefPtr<Download>);
    void did_install(u64 download_id, bool succeeded);
    void finish_download(NonnullRefPtr<Download>, bool succeeded);
    void did_change_languages();

    struct PendingTranslation {
        SessionId session_id { 0 };
        Function<void(Optional<Vector<Web::TranslationRun>>)> on_complete;
    };

    NonnullRefPtr<Core::WeakEventLoopReference> m_event_loop;
    FFI::Translator* m_translator { nullptr };
    SessionId m_last_session_id { 0 };
    u64 m_last_request_id { 0 };
    HashMap<u64, PendingTranslation> m_pending_translations;
    // By the model's directory.
    HashMap<ByteString, NonnullRefPtr<Download>> m_downloads;
    HashTable<ByteString> m_failed_downloads;
};

}
