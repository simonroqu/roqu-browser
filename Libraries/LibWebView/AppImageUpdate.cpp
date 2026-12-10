/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/LexicalPath.h>
#include <LibCore/Environment.h>
#include <LibCore/EventLoop.h>
#include <LibCore/System.h>
#include <LibHTTP/HeaderList.h>
#include <LibRequests/NetworkError.h>
#include <LibRequests/Request.h>
#include <LibRequests/RequestClient.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/Loader/UserAgent.h>
#include <LibWebView/AppImageUpdate.h>
#include <LibWebView/Application.h>
#include <LibWebView/SystemDescription.h>

#if defined(AK_OS_LINUX) && defined(LADYBIRD_HAS_UPDATE_CHECK)
#    include <RustFFI.h>
#endif

namespace WebView {

#if defined(AK_OS_LINUX) && defined(LADYBIRD_HAS_UPDATE_CHECK)

static constexpr size_t maximum_sha256sum_size = 4 * KiB;
// ponytail: the AppImage is kept in memory until it is written (about 120 MiB); stream it to a file if it grows a lot.
static constexpr size_t maximum_appimage_size = 1 * GiB;
static constexpr u32 maximum_redirects = 10;

Optional<ByteString> AppImageUpdater::replaceable_appimage()
{
    // The AppImage runtime names the file that it mounted.
    auto appimage = Core::Environment::get("APPIMAGE"sv);
    if (!appimage.has_value() || !appimage->starts_with('/'))
        return {};
    ByteString path = *appimage;
    if (Core::System::access(LexicalPath::dirname(path), W_OK).is_error())
        return {};
    return path;
}

void AppImageUpdater::install(ByteString appimage, String version, Function<void(ErrorOr<void>)> on_finished)
{
    VERIFY(!is_installing());
    m_appimage = move(appimage);
    m_version = move(version);
    m_on_finished = move(on_finished);

    auto const& traits = install_method_traits(InstallMethod::AppImage);
    auto architecture = describe_current_system().architecture;
    auto architecture_name = architecture == Architecture::X86_64 ? traits.x86_64_name
        : architecture == Architecture::AArch64                   ? traits.aarch64_name
                                                                  : Optional<StringView> {};
    if (!architecture_name.has_value()) {
        finish(Error::from_string_literal("No AppImage is built for this architecture"));
        return;
    }

    auto appimage_url = ByteString::formatted("https://github.com/simonroqu/roqu-browser/releases/download/v{0}/roqu-browser-{0}-Linux-{1}.AppImage", m_version, *architecture_name);
    auto sha256sum_url = URL::Parser::basic_parse(ByteString::formatted("https://raw.githubusercontent.com/simonroqu/roqu-browser/releases-feed/roqu-browser-{}-Linux-{}.AppImage.sha256", m_version, *architecture_name));
    auto parsed_appimage_url = URL::Parser::basic_parse(appimage_url);
    if (!sha256sum_url.has_value() || !parsed_appimage_url.has_value()) {
        finish(Error::from_string_literal("The update's address is invalid"));
        return;
    }

    fetch(*sha256sum_url, maximum_sha256sum_size, [this, appimage_url = parsed_appimage_url.release_value()](ErrorOr<ByteBuffer> sha256sum) mutable {
        if (sha256sum.is_error()) {
            finish(sha256sum.release_error());
            return;
        }
        m_sha256sum = sha256sum.release_value();
        fetch(appimage_url, maximum_appimage_size, [this](ErrorOr<ByteBuffer> appimage) {
            if (appimage.is_error()) {
                finish(appimage.release_error());
                return;
            }
            auto bytes = [](ReadonlyBytes bytes) { return FFI::FfiBytes { bytes.data(), bytes.size() }; };
            auto result = FFI::webview_install_appimage_update(bytes(m_appimage.bytes()), bytes(appimage.value().bytes()), bytes(m_sha256sum.bytes()));
            switch (result) {
            case FFI::FfiAppImageInstallResult::Installed:
                m_installed_version = m_version;
                finish({});
                return;
            case FFI::FfiAppImageInstallResult::BadChecksumFile:
                finish(Error::from_string_literal("The update's checksum file is invalid"));
                return;
            case FFI::FfiAppImageInstallResult::ChecksumMismatch:
                finish(Error::from_string_literal("The downloaded update does not match its checksum"));
                return;
            case FFI::FfiAppImageInstallResult::NotAnAppImage:
                finish(Error::from_string_literal("The downloaded update is not an AppImage"));
                return;
            case FFI::FfiAppImageInstallResult::WriteFailed:
                finish(Error::from_string_literal("Unable to write the update in place of the AppImage"));
                return;
            }
            VERIFY_NOT_REACHED();
        });
    });
}

void AppImageUpdater::finish(ErrorOr<void> result)
{
    m_sha256sum.clear();
    if (auto on_finished = move(m_on_finished))
        on_finished(move(result));
}

// RequestServer leaves redirects to its callers, and GitHub's release downloads redirect to where the files are.
// ponytail: no timeout; a request that hangs blocks updates until the next start.
void AppImageUpdater::fetch(URL::URL const& url, size_t maximum_size, FetchCallback on_finished, u32 redirect_count)
{
    auto client = Application::request_server_client(IsPrivate::No);
    if (client.is_error()) {
        on_finished(client.release_error());
        return;
    }

    auto headers = HTTP::HeaderList::create();
    headers->set({ "User-Agent"sv, Web::default_user_agent });
    m_request = client.value()->start_request("GET"sv, url, {}, *headers, {}, HTTP::CacheMode::NoStore, HTTP::Cookie::IncludeCredentials::No);
    if (!m_request) {
        on_finished(Error::from_string_literal("Unable to start the request for the update"));
        return;
    }

    struct State : RefCounted<State> {
        URL::URL url;
        size_t maximum_size { 0 };
        u32 redirect_count { 0 };
        FetchCallback on_finished;
        ByteBuffer body;
        Optional<URL::URL> redirect;
        Optional<StringView> error;
    };
    auto state = adopt_ref(*new State);
    state->url = url;
    state->maximum_size = maximum_size;
    state->redirect_count = redirect_count;
    state->on_finished = move(on_finished);

    auto receive = [state](ReadonlyBytes data) {
        if (state->redirect.has_value() || state->error.has_value())
            return;
        if (data.size() > state->maximum_size - state->body.size()) {
            state->error = "The update is too large"sv;
            return;
        }
        if (state->body.try_append(data).is_error())
            state->error = "Not enough memory for the update"sv;
    };

    m_request->set_unbuffered_request_callbacks(
        [state](NonnullRefPtr<HTTP::HeaderList> response_headers, Optional<u32> response_code, Optional<String> const&, Requests::CacheState) {
            auto code = response_code.value_or(0);
            if (code >= 300 && code < 400) {
                auto location = response_headers->get("Location"sv);
                auto target = location.has_value() ? state->url.complete_url(*location) : Optional<URL::URL> {};
                if (target.has_value() && target->scheme() == "https"sv && state->redirect_count < maximum_redirects)
                    state->redirect = target.release_value();
                else
                    state->error = "The update's download redirected badly"sv;
            } else if (code < 200 || code >= 300) {
                warnln("Unable to download the update: received HTTP status {}", code);
                state->error = "The server did not send the update"sv;
            }
        },
        [receive](Requests::ResponseData data) { receive(data.bytes()); },
        [receive](Core::ImmutableBytes data) { receive(data.bytes()); },
        [weak_this = make_weak_ptr(), state](u64, Requests::RequestTimingInfo const&, Optional<Requests::NetworkError> network_error) {
            if (!weak_this)
                return;

            // A request cannot be destroyed from inside its own callback.
            Core::deferred_invoke([request = move(weak_this->m_request)] { });

            if (network_error.has_value()) {
                warnln("Unable to download the update: {}", Requests::network_error_to_string(*network_error));
                state->on_finished(Error::from_string_literal("The download of the update failed"));
            } else if (state->error.has_value()) {
                state->on_finished(Error::from_string_view(*state->error));
            } else if (state->redirect.has_value()) {
                // NB: Start the next request once this one has been let go of.
                Core::deferred_invoke([weak_this, state] {
                    if (weak_this)
                        weak_this->fetch(*state->redirect, state->maximum_size, move(state->on_finished), state->redirect_count + 1);
                });
            } else {
                state->on_finished(move(state->body));
            }
        });
}

#endif

}
