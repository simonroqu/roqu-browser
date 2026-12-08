/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/LexicalPath.h>
#include <LibCore/Directory.h>
#include <LibCore/EventLoop.h>
#include <LibCore/File.h>
#include <LibCore/Timer.h>
#include <LibFileSystem/FileSystem.h>
#include <LibHTTP/HeaderList.h>
#include <LibRequests/Request.h>
#include <LibRequests/RequestClient.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/Loader/UserAgent.h>
#include <LibWebView/Application.h>
#include <LibWebView/Spelling.h>

#include <RustFFI.h>

namespace WebView {

static DictionarySpellChecker* s_the { nullptr };

DictionarySpellChecker* DictionarySpellChecker::the()
{
    return s_the;
}

static FFI::FfiBytes ffi_bytes(StringView string)
{
    return { reinterpret_cast<u8 const*>(string.characters_without_null_termination()), string.length() };
}

static Vector<u16> code_units(Utf16String const& text)
{
    auto view = text.utf16_view();
    Vector<u16> units;
    units.ensure_capacity(view.length_in_code_units());
    for (size_t i = 0; i < view.length_in_code_units(); ++i)
        units.unchecked_append(view.code_unit_at(i));
    return units;
}

// Learned words are kept with the profile's data, one per line.
static ByteString learned_words_path()
{
    return LexicalPath::join(Application::the().profile().paths().data, "SpellingWords.txt"sv).string();
}

DictionarySpellChecker::DictionarySpellChecker()
    : m_speller(FFI::webview_speller_create(ffi_bytes(learned_words_path())))
{
    s_the = this;
}

DictionarySpellChecker::~DictionarySpellChecker()
{
    s_the = nullptr;
    FFI::webview_speller_destroy(m_speller);
}

ByteString DictionarySpellChecker::own_dictionaries_directory()
{
    return LexicalPath::join(Application::the().profile().paths().data, "Dictionaries"sv).string();
}

Vector<DictionarySpellChecker::Dictionary> DictionarySpellChecker::installed_dictionaries() const
{
    auto own_directory = own_dictionaries_directory();
    Vector<ByteString> directories { own_directory };
#if !defined(AK_OS_WINDOWS)
    // Where Linux distributions and the BSDs put Hunspell's dictionaries (packages hunspell-de, hunspell-en_us, …).
    directories.extend({ "/usr/share/hunspell"sv, "/usr/share/myspell"sv, "/usr/share/myspell/dicts"sv, "/usr/local/share/hunspell"sv });
#endif
    Vector<FFI::FfiBytes> ffi_directories;
    for (auto const& directory : directories)
        ffi_directories.append(ffi_bytes(directory));

    struct Context {
        Vector<Dictionary> dictionaries;
        ByteString own_directory;
    } context { {}, own_directory };
    FFI::webview_find_dictionaries(ffi_directories.data(), ffi_directories.size(), &context, [](void* context_pointer, FFI::FfiBytes language, FFI::FfiBytes aff, FFI::FfiBytes dic) {
        auto& context = *static_cast<Context*>(context_pointer);
        auto string = [](FFI::FfiBytes bytes) { return StringView { bytes.data, bytes.length }; };
        auto aff_path = ByteString { string(aff) };
        context.dictionaries.append({
            .language = MUST(String::from_utf8(string(language))),
            .aff = aff_path,
            .dic = ByteString { string(dic) },
            .is_own = aff_path.starts_with(context.own_directory),
        });
    });
    return move(context.dictionaries);
}

static StringView primary_subtag(StringView language)
{
    return language.find_first_split_view('-');
}

Vector<String> DictionarySpellChecker::languages_in_effect() const
{
    if (auto const& picked = Application::settings().spelling_languages(); picked.has_value())
        return *picked;

    auto installed = installed_dictionaries();
    Vector<String> languages;
    for (auto const& website_language : Application::settings().languages()) {
        // The same language, or else one of the same language for another region (de for de-DE, en-GB for en).
        auto exact = installed.first_matching([&](auto const& dictionary) { return dictionary.language.equals_ignoring_ascii_case(website_language); });
        auto related = installed.first_matching([&](auto const& dictionary) { return primary_subtag(dictionary.language).equals_ignoring_ascii_case(primary_subtag(website_language)); });
        auto match = exact.has_value() ? exact : related;
        if (match.has_value() && !languages.contains_slow(match->language))
            languages.append(match->language);
    }
    return languages;
}

void DictionarySpellChecker::reload()
{
    m_loaded = false;
}

// ponytail: the dictionaries are read on the main thread, once and after each change (about 0.1 s per language);
// read them on a thread if that shows.
void DictionarySpellChecker::load_if_needed()
{
    if (m_loaded)
        return;
    m_loaded = true;

    auto languages = languages_in_effect();
    Vector<FFI::FfiBytes> affs;
    Vector<FFI::FfiBytes> dics;
    auto installed = installed_dictionaries();
    for (auto const& dictionary : installed) {
        if (!languages.contains_slow(dictionary.language))
            continue;
        affs.append(ffi_bytes(dictionary.aff));
        dics.append(ffi_bytes(dictionary.dic));
    }
    FFI::webview_speller_set_dictionaries(m_speller, affs.data(), dics.data(), affs.size());
}

void DictionarySpellChecker::close_document_tag(DocumentTag tag)
{
    FFI::webview_speller_forget_tag(m_speller, tag);
}

void DictionarySpellChecker::check(DocumentTag tag, Utf16String const& text, Function<void(Vector<Web::SpellingError>)> on_complete)
{
    Vector<Web::SpellingError> errors;
    if (Application::settings().spell_checking_enabled()) {
        load_if_needed();
        auto units = code_units(text);
        FFI::webview_speller_check(m_speller, tag, units.data(), units.size(), &errors, [](void* context, u32 offset, u32 length) {
            static_cast<Vector<Web::SpellingError>*>(context)->append({ offset, length });
        });
    }
    // NB: The answer comes later, as the other spell checkers' do.
    Core::deferred_invoke([on_complete = move(on_complete), errors = move(errors)] mutable { on_complete(move(errors)); });
}

void DictionarySpellChecker::guesses(DocumentTag, Utf16String const& word, Function<void(Vector<Utf16String>)> on_complete)
{
    load_if_needed();
    Vector<Utf16String> guesses;
    auto units = code_units(word);
    FFI::webview_speller_guesses(m_speller, units.data(), units.size(), &guesses, [](void* context, FFI::FfiBytes guess) {
        static_cast<Vector<Utf16String>*>(context)->append(Utf16String::from_utf8_with_replacement_character(StringView { guess.data, guess.length }));
    });
    on_complete(move(guesses));
}

void DictionarySpellChecker::ignore(DocumentTag tag, Utf16String const& word)
{
    auto units = code_units(word);
    FFI::webview_speller_ignore(m_speller, tag, units.data(), units.size());
}

void DictionarySpellChecker::learn(DocumentTag, Utf16String const& word)
{
    auto units = code_units(word);
    if (!FFI::webview_speller_learn(m_speller, units.data(), units.size()))
        warnln("Could not save the learned word to {}", learned_words_path());
}

// https://github.com/wooorm/dictionaries: the dictionaries of LibreOffice and others, in UTF-8, one folder each.
static constexpr Array downloadable = {
    "bg"sv, "br"sv, "ca"sv, "ca-valencia"sv, "cs"sv, "cy"sv, "da"sv, "de"sv, "de-AT"sv, "de-CH"sv, "el"sv, "el-polyton"sv,
    "en"sv, "en-AU"sv, "en-CA"sv, "en-GB"sv, "en-ZA"sv, "eo"sv, "es"sv, "es-AR"sv, "es-BO"sv, "es-CL"sv, "es-CO"sv,
    "es-CR"sv, "es-CU"sv, "es-DO"sv, "es-EC"sv, "es-GT"sv, "es-HN"sv, "es-MX"sv, "es-NI"sv, "es-PA"sv, "es-PE"sv,
    "es-PH"sv, "es-PR"sv, "es-PY"sv, "es-SV"sv, "es-US"sv, "es-UY"sv, "es-VE"sv, "et"sv, "eu"sv, "fa"sv, "fo"sv, "fr"sv,
    "fur"sv, "fy"sv, "ga"sv, "gd"sv, "gl"sv, "he"sv, "hr"sv, "hu"sv, "hy"sv, "hyw"sv, "ia"sv, "ie"sv, "is"sv, "it"sv,
    "ka"sv, "ko"sv, "la"sv, "lb"sv, "lt"sv, "ltg"sv, "lv"sv, "mk"sv, "mn"sv, "nb"sv, "nds"sv, "ne"sv, "nl"sv, "nn"sv,
    "oc"sv, "pl"sv, "pt"sv, "pt-PT"sv, "ro"sv, "ru"sv, "rw"sv, "sk"sv, "sl"sv, "sr"sv, "sr-Latn"sv, "sv"sv, "sv-FI"sv,
    "tk"sv, "tr"sv, "uk"sv, "vi"sv
};

ReadonlySpan<StringView> DictionarySpellChecker::downloadable_languages()
{
    return downloadable.span();
}

// The biggest dictionary there is about 15 MB.
static constexpr size_t maximum_dictionary_file_size = 64 * MiB;
static constexpr auto download_timeout = AK::Duration::from_seconds(120);

struct DictionarySpellChecker::Download : public RefCounted<Download> {
    String language;
    Vector<Function<void(Optional<String>)>> on_done;
    Vector<ByteBuffer> files;
    RefPtr<Requests::Request> request;
    RefPtr<Core::Timer> timeout;
};

void DictionarySpellChecker::download(String language, Function<void(Optional<String>)> on_done)
{
    if (!downloadable.span().contains_slow(language.bytes_as_string_view())) {
        on_done("Roqu Browser has no dictionary to download for this language."_string);
        return;
    }
    if (auto existing = m_downloads.get(language); existing.has_value()) {
        (*existing)->on_done.append(move(on_done));
        return;
    }
    auto download = adopt_ref(*new Download);
    download->language = language;
    download->on_done.append(move(on_done));
    m_downloads.set(language, download);
    fetch_next_file(download);
}

// Fetches index.aff, then index.dic, and saves both once both arrived.
void DictionarySpellChecker::fetch_next_file(NonnullRefPtr<Download> download)
{
    auto finish = [this, download](Optional<String> error) {
        // NB: A request cannot be destroyed from inside its own callback.
        Core::deferred_invoke([this, download, error = move(error)] {
            if (download->timeout)
                download->timeout->stop();
            download->request = nullptr;
            m_downloads.remove(download->language);
            if (!error.has_value())
                reload();
            for (auto& on_done : download->on_done)
                on_done(error);
        });
    };

    if (download->files.size() == 2) {
        auto directory = LexicalPath::join(own_dictionaries_directory(), download->language);
        auto saved = [&]() -> ErrorOr<void> {
            TRY(Core::Directory::create(directory.string(), Core::Directory::CreateDirectories::Yes));
            for (size_t i = 0; i < 2; ++i) {
                auto file = TRY(Core::File::open(directory.append(i == 0 ? "index.aff"sv : "index.dic"sv).string(), Core::File::OpenMode::Write | Core::File::OpenMode::Truncate));
                TRY(file->write_until_depleted(download->files[i]));
            }
            return {};
        }();
        finish(saved.is_error() ? Optional<String> { MUST(String::formatted("Roqu Browser could not save the dictionary: {}", saved.error())) } : Optional<String> {});
        return;
    }

    auto url = URL::Parser::basic_parse(ByteString::formatted("https://raw.githubusercontent.com/wooorm/dictionaries/main/dictionaries/{}/index.{}",
        download->language, download->files.is_empty() ? "aff"sv : "dic"sv));
    auto client = Application::request_server_client(IsPrivate::No);
    if (!url.has_value() || client.is_error()) {
        finish("Roqu Browser could not start the download."_string);
        return;
    }
    auto headers = HTTP::HeaderList::create();
    headers->set({ "User-Agent"sv, Web::default_user_agent });
    download->request = client.value()->start_request("GET"sv, *url, {}, *headers, {}, HTTP::CacheMode::NoStore, HTTP::Cookie::IncludeCredentials::No);
    if (!download->request) {
        finish("Roqu Browser could not start the download."_string);
        return;
    }
    download->timeout = Core::Timer::create_single_shot(download_timeout, [download, finish] {
        if (download->request)
            download->request->stop();
        finish("The download took too long. Try again."_string);
    });
    download->timeout->start();
    download->request->set_buffered_request_finished_callback(
        [this, download, finish](u64, Requests::RequestTimingInfo const&, Optional<Requests::NetworkError> const& network_error,
            HTTP::HeaderList const&, Optional<u32> response_code, Optional<String> const&, Requests::CacheState, Core::ImmutableBytes payload) {
            if (download->timeout)
                download->timeout->stop();
            if (network_error.has_value() || response_code.value_or(0) != 200 || payload.size() == 0 || payload.size() > maximum_dictionary_file_size) {
                finish("Roqu Browser could not download the dictionary. Check the connection and try again."_string);
                return;
            }
            download->files.append(MUST(ByteBuffer::copy(payload.bytes())));
            Core::deferred_invoke([this, download] {
                download->request = nullptr;
                fetch_next_file(download);
            });
        });
}

ErrorOr<void> DictionarySpellChecker::remove_own(StringView language)
{
    auto dictionary = installed_dictionaries().first_matching([&](auto const& dictionary) { return dictionary.is_own && dictionary.language == language; });
    if (!dictionary.has_value())
        return Error::from_string_literal("There is no such dictionary of Roqu Browser");
    // A downloaded one is a folder of its own; one the user put there is a pair of files.
    auto parent = LexicalPath { dictionary->aff }.parent();
    if (LexicalPath { dictionary->aff }.basename() == "index.aff"sv && parent.string() != own_dictionaries_directory())
        TRY(FileSystem::remove(parent.string(), FileSystem::RecursionMode::Allowed));
    else {
        TRY(FileSystem::remove(dictionary->aff, FileSystem::RecursionMode::Disallowed));
        TRY(FileSystem::remove(dictionary->dic, FileSystem::RecursionMode::Disallowed));
    }
    reload();
    return {};
}

}
