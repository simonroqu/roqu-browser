/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/LexicalPath.h>
#include <LibCore/EventLoop.h>
#include <LibCore/Timer.h>
#include <LibFileSystem/FileSystem.h>
#include <LibHTTP/HeaderList.h>
#include <LibRequests/Request.h>
#include <LibRequests/RequestClient.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/Loader/UserAgent.h>
#include <LibWebView/Application.h>
#include <LibWebView/LocalTranslator.h>

#include <RustFFI.h>

namespace WebView {

// The biggest model has about 60 MB.
static constexpr size_t maximum_file_size = 256 * MiB;
static constexpr auto download_timeout = AK::Duration::from_seconds(15 * 60);

// NB: The translator's threads hand their answers to the main thread, which drops them once the translator is gone.
static LocalTranslator* s_the { nullptr };

static FFI::FfiBytes ffi_bytes(ReadonlyBytes bytes)
{
    return { bytes.data(), bytes.size() };
}

static FFI::FfiBytes ffi_bytes(StringView string)
{
    return ffi_bytes(string.bytes());
}

static StringView string_view(FFI::FfiBytes bytes)
{
    return { bytes.data, bytes.length };
}

bool LocalTranslator::is_supported()
{
    return FFI::webview_translator_is_supported();
}

Vector<String> LocalTranslator::languages()
{
    Vector<String> languages;
    FFI::webview_translation_languages(&languages, [](void* languages, FFI::FfiBytes language) {
        static_cast<Vector<String>*>(languages)->append(MUST(String::from_utf8(string_view(language))));
    });
    return languages;
}

LocalTranslator::LocalTranslator()
    : m_event_loop(Core::EventLoop::current_weak())
{
    VERIFY(!s_the);
    s_the = this;
    m_translator = FFI::webview_translator_create({
        .context = m_event_loop.ptr(),
        .on_translated = [](void* event_loop, u64 request_id, FFI::FfiTranslationRun const* ffi_runs, size_t count) {
            Optional<Vector<Web::TranslationRun>> runs;
            if (count > 0) {
                runs = Vector<Web::TranslationRun> {};
                for (auto const& run : ReadonlySpan<FFI::FfiTranslationRun> { ffi_runs, count })
                    runs->append({ Utf16String::from_utf8(string_view(run.text)), run.token, run.keep_as_is });
            }
            static_cast<Core::WeakEventLoopReference*>(event_loop)->deferred_invoke([request_id, runs = move(runs)]() mutable {
                if (!s_the)
                    return;
                if (auto translation = s_the->m_pending_translations.take(request_id); translation.has_value())
                    translation->on_complete(move(runs));
            }); },
        .on_installed = [](void* event_loop, u64 request_id, bool succeeded) { static_cast<Core::WeakEventLoopReference*>(event_loop)->deferred_invoke([request_id, succeeded] {
                                                                                   if (s_the)
                                                                                       s_the->did_install(request_id, succeeded);
                                                                               }); },
    });
}

LocalTranslator::~LocalTranslator()
{
    s_the = nullptr;
    FFI::webview_translator_destroy(m_translator);
}

ByteString LocalTranslator::Leg::directory() const
{
    return LexicalPath::join(Application::the().profile().paths().data, "Translation"sv, ByteString::formatted("{}-{}", source, target)).string();
}

bool LocalTranslator::Leg::is_installed() const
{
    return FileSystem::is_directory(directory());
}

String const& LocalTranslator::Leg::language() const
{
    return source == "en"sv ? target : source;
}

Vector<LocalTranslator::Leg> LocalTranslator::legs(StringView source_language, StringView target_language)
{
    Vector<Leg> legs;
    FFI::webview_translation_legs(ffi_bytes(source_language), ffi_bytes(target_language), &legs, [](void* legs, FFI::FfiBytes source, FFI::FfiBytes target) {
        static_cast<Vector<Leg>*>(legs)->append({ MUST(String::from_utf8(string_view(source))), MUST(String::from_utf8(string_view(target))) });
    });
    return legs;
}

void LocalTranslator::detect_language(Web::TranslationLanguageSample const& sample, Function<void(Optional<String>)> on_complete)
{
    auto text = sample.text.to_utf8();
    auto detected = string_view(FFI::webview_detect_language(ffi_bytes(text.bytes_as_string_view()), ffi_bytes(sample.declared_language.has_value() ? sample.declared_language->bytes_as_string_view() : ""sv)));
    auto language = detected.is_empty() ? sample.declared_language : MUST(String::from_utf8(detected));
    Core::deferred_invoke([on_complete = move(on_complete), language = move(language)]() mutable { on_complete(move(language)); });
}

void LocalTranslator::target_languages(String const& source_language, Vector<String> const& candidates, Function<void(Vector<TargetLanguage>)> on_complete)
{
    Vector<TargetLanguage> target_languages;
    for (auto const& candidate : candidates) {
        auto legs = LocalTranslator::legs(source_language, candidate);
        if (legs.is_empty())
            continue;
        TargetLanguage target { .language = candidate };
        for (auto const& leg : legs) {
            if (leg.is_installed())
                continue;
            target.needs_download = true;
            target.languages_to_download.append(leg.language());
            target.downloading |= m_downloads.contains(leg.directory());
            target.download_failed |= m_failed_downloads.contains(leg.directory());
        }
        target_languages.append(move(target));
    }
    Core::deferred_invoke([on_complete = move(on_complete), target_languages = move(target_languages)]() mutable { on_complete(move(target_languages)); });
}

Translator::SessionId LocalTranslator::create_session(String const& source_language, String const& target_language, bool)
{
    auto session_id = ++m_last_session_id;
    Vector<ByteString> directories;
    for (auto const& leg : legs(source_language, target_language))
        directories.append(leg.directory());
    Vector<FFI::FfiBytes> ffi_directories;
    for (auto const& directory : directories)
        ffi_directories.append(ffi_bytes(directory));
    FFI::webview_translator_open_session(m_translator, session_id, ffi_directories.data(), ffi_directories.size());
    return session_id;
}

void LocalTranslator::close_session(SessionId session_id)
{
    FFI::webview_translator_close_session(m_translator, session_id);
    m_pending_translations.remove_all_matching([&](auto, auto const& translation) { return translation.session_id == session_id; });
}

void LocalTranslator::translate(SessionId session_id, Web::TranslationUnit unit, Function<void(Optional<Vector<Web::TranslationRun>>)> on_complete)
{
    auto request_id = ++m_last_request_id;
    m_pending_translations.set(request_id, { session_id, move(on_complete) });

    Vector<String> texts;
    for (auto const& run : unit.runs)
        texts.append(run.text.to_utf8());
    Vector<FFI::FfiTranslationRun> runs;
    for (size_t i = 0; i < unit.runs.size(); ++i)
        runs.append({ ffi_bytes(texts[i].bytes_as_string_view()), unit.runs[i].token, unit.runs[i].keep_as_is });
    FFI::webview_translator_translate(m_translator, session_id, request_id, runs.data(), runs.size());
}

// One model's download: Mozilla's list of models, then the model's files, all of which are then unpacked at once.
struct LocalTranslator::Download : public RefCounted<Download> {
    struct File {
        ByteString name;
        ByteString url;
        ByteString sha256;
        ByteBuffer packed {};
    };

    u64 id { 0 };
    Leg leg;
    bool has_list { false };
    Vector<File> files;
    size_t next_file { 0 };
    RefPtr<Requests::Request> request;
    RefPtr<Core::Timer> timeout;
};

void LocalTranslator::download_languages(String const& source_language, String const& target_language)
{
    for (auto& leg : legs(source_language, target_language)) {
        auto directory = leg.directory();
        if (leg.is_installed() || m_downloads.contains(directory))
            continue;
        m_failed_downloads.remove(directory);
        auto download = adopt_ref(*new Download);
        download->id = ++m_last_request_id;
        download->leg = move(leg);
        download->timeout = Core::Timer::create_single_shot(download_timeout, [this, download = download.ptr()] {
            finish_download(*download, false);
        });
        download->timeout->start();
        m_downloads.set(directory, download);
        fetch_next_file(download);
    }
    did_change_languages();
}

void LocalTranslator::fetch_next_file(NonnullRefPtr<Download> download)
{
    if (download->has_list && download->next_file == download->files.size()) {
        Vector<FFI::FfiModelFile> files;
        for (auto const& file : download->files)
            files.append({ ffi_bytes(file.name), ffi_bytes(file.packed.bytes()), ffi_bytes(file.sha256) });
        FFI::webview_translator_install(m_translator, download->id, ffi_bytes(download->leg.directory()), files.data(), files.size());
        download->files.clear();
        return;
    }

    auto url = URL::Parser::basic_parse(download->has_list ? download->files[download->next_file].url.view() : string_view(FFI::webview_translation_models_url()));
    auto client = Application::request_server_client(IsPrivate::No);
    if (url.has_value() && !client.is_error()) {
        auto headers = HTTP::HeaderList::create();
        headers->set({ "User-Agent"sv, Web::default_user_agent });
        download->request = client.value()->start_request("GET"sv, *url, {}, *headers, {}, HTTP::CacheMode::NoStore, HTTP::Cookie::IncludeCredentials::No);
    }
    if (!download->request) {
        finish_download(download, false);
        return;
    }
    download->request->set_buffered_request_finished_callback(
        [this, download](u64, Requests::RequestTimingInfo const&, Optional<Requests::NetworkError> const& network_error,
            HTTP::HeaderList const&, Optional<u32> response_code, Optional<String> const&, Requests::CacheState, Core::ImmutableBytes payload) {
            auto succeeded = !network_error.has_value() && response_code == 200u && payload.size() > 0 && payload.size() <= maximum_file_size;
            if (succeeded && download->has_list) {
                download->files[download->next_file++].packed = MUST(ByteBuffer::copy(payload.bytes()));
            } else if (succeeded) {
                download->has_list = true;
                FFI::webview_translation_model_files(ffi_bytes(payload.bytes()), ffi_bytes(download->leg.source.bytes_as_string_view()), ffi_bytes(download->leg.target.bytes_as_string_view()), &download->files, [](void* files, FFI::FfiBytes name, FFI::FfiBytes url, FFI::FfiBytes sha256) {
                    static_cast<Vector<Download::File>*>(files)->append({ string_view(name), string_view(url), string_view(sha256) });
                });
                succeeded = !download->files.is_empty();
            }
            if (!succeeded)
                warnln("Could not download the translation model {}-{}: status {}, {} bytes{}", download->leg.source, download->leg.target, response_code.value_or(0), payload.size(), network_error.has_value() ? ", network error"sv : ""sv);
            // NB: A request can't be destroyed from inside its own callback.
            Core::deferred_invoke([this, download, succeeded] {
                if (m_downloads.get(download->leg.directory()) != download)
                    return;
                download->request = nullptr;
                if (succeeded)
                    fetch_next_file(download);
                else
                    finish_download(download, false);
            });
        });
}

void LocalTranslator::did_install(u64 download_id, bool succeeded)
{
    for (auto const& [directory, download] : m_downloads) {
        if (download->id == download_id) {
            finish_download(download, succeeded);
            return;
        }
    }
}

void LocalTranslator::finish_download(NonnullRefPtr<Download> download, bool succeeded)
{
    auto directory = download->leg.directory();
    if (download->request)
        download->request->stop();
    download->timeout->stop();
    m_downloads.remove(directory);
    if (!succeeded)
        m_failed_downloads.set(directory);
    did_change_languages();
}

void LocalTranslator::did_change_languages()
{
    if (on_languages_changed)
        on_languages_changed();
}

}
