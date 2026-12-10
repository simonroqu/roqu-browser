/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/LexicalPath.h>
#include <LibCore/Environment.h>
#include <LibCore/EventLoop.h>
#include <LibCore/StandardPaths.h>
#include <LibCore/System.h>
#include <LibHTTP/HeaderList.h>
#include <LibRequests/NetworkError.h>
#include <LibRequests/Request.h>
#include <LibRequests/RequestClient.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/Loader/UserAgent.h>
#include <LibWebView/Application.h>
#include <LibWebView/SelfUpdate.h>
#include <LibWebView/SystemDescription.h>

#if defined(ROQU_HAS_SELF_UPDATE)
#    include <RustFFI.h>
#endif

namespace WebView {

#if defined(ROQU_HAS_SELF_UPDATE)

static constexpr size_t maximum_sha256sum_size = 4 * KiB;
// ponytail: the update is kept in memory until it is written (about 120 MiB); stream it to a file if it grows a lot.
static constexpr size_t maximum_update_size = 1 * GiB;
static constexpr u32 maximum_redirects = 10;

#    if defined(AK_OS_LINUX)
static constexpr auto install_method = InstallMethod::AppImage;
static constexpr auto platform = "Linux"sv;
static constexpr auto extension = "AppImage"sv;
#    else
static constexpr auto install_method = InstallMethod::WindowsInstaller;
static constexpr auto platform = "Windows"sv;
static constexpr auto extension = "exe"sv;
#    endif

Optional<ByteString> SelfUpdater::update_target()
{
#    if defined(AK_OS_LINUX)
    // The AppImage runtime names the file that it mounted.
    auto appimage = Core::Environment::get("APPIMAGE"sv);
    if (!appimage.has_value() || !appimage->starts_with('/'))
        return {};
    ByteString path = *appimage;
    if (Core::System::access(LexicalPath::dirname(path), W_OK).is_error())
        return {};
    return path;
#    else
    // Only the browser that the installer put in place can be updated by the next installer.
    if (!current_windows_installation().has_value())
        return {};
    return windows_installer_path();
#    endif
}

#    if defined(AK_OS_WINDOWS)
ByteString SelfUpdater::windows_installer_path()
{
    return LexicalPath::join(Core::StandardPaths::tempfile_directory(), "roqu-browser-update"sv, "setup.exe"sv).string();
}

// /UPDATE has the installer wait for the browser to end and start it again once it is done (innosetup_update.iss).
Vector<ByteString> SelfUpdater::windows_installer_arguments()
{
    auto installation = current_windows_installation();
    auto for_all_users = installation.has_value() && installation->for_all_users;
    return { "/SILENT"sv, "/SUPPRESSMSGBOXES"sv, "/NORESTART"sv, "/UPDATE"sv, for_all_users ? "/ALLUSERS"sv : "/CURRENTUSER"sv };
}
#    endif

void SelfUpdater::install(ByteString target, String version, Function<void(ErrorOr<void>)> on_finished)
{
    VERIFY(!is_installing());
    m_target = move(target);
    m_version = move(version);
    m_on_finished = move(on_finished);

    auto const& traits = install_method_traits(install_method);
    auto architecture = describe_current_system().architecture;
    auto architecture_name = architecture == Architecture::X86_64 ? traits.x86_64_name
        : architecture == Architecture::AArch64                   ? traits.aarch64_name
                                                                  : Optional<StringView> {};
    if (!architecture_name.has_value()) {
        finish(Error::from_string_literal("No update is built for this architecture"));
        return;
    }

    auto file_name = ByteString::formatted("roqu-browser-{}-{}-{}.{}", m_version, platform, *architecture_name, extension);
    auto update_url = URL::Parser::basic_parse(ByteString::formatted("https://github.com/simonroqu/roqu-browser/releases/download/v{}/{}", m_version, file_name));
    auto sha256sum_url = URL::Parser::basic_parse(ByteString::formatted("https://raw.githubusercontent.com/simonroqu/roqu-browser/releases-feed/{}.sha256", file_name));
    if (!sha256sum_url.has_value() || !update_url.has_value()) {
        finish(Error::from_string_literal("The update's address is invalid"));
        return;
    }

    fetch(*sha256sum_url, maximum_sha256sum_size, [this, update_url = update_url.release_value()](ErrorOr<ByteBuffer> sha256sum) mutable {
        if (sha256sum.is_error()) {
            finish(sha256sum.release_error());
            return;
        }
        m_sha256sum = sha256sum.release_value();
        fetch(update_url, maximum_update_size, [this](ErrorOr<ByteBuffer> update) {
            if (update.is_error()) {
                finish(update.release_error());
                return;
            }
            auto result = put_in_place(update.value().bytes());
            if (!result.is_error())
                m_installed_version = m_version;
            finish(move(result));
        });
    });
}

ErrorOr<void> SelfUpdater::put_in_place(ReadonlyBytes update)
{
    auto bytes = [](ReadonlyBytes bytes) { return FFI::FfiBytes { bytes.data(), bytes.size() }; };
#    if defined(AK_OS_LINUX)
    switch (FFI::webview_install_appimage_update(bytes(m_target.bytes()), bytes(update), bytes(m_sha256sum.bytes()))) {
    case FFI::FfiAppImageInstallResult::Installed:
        return {};
    case FFI::FfiAppImageInstallResult::BadChecksumFile:
        return Error::from_string_literal("The update's checksum file is invalid");
    case FFI::FfiAppImageInstallResult::ChecksumMismatch:
        return Error::from_string_literal("The downloaded update does not match its checksum");
    case FFI::FfiAppImageInstallResult::NotAnAppImage:
        return Error::from_string_literal("The downloaded update is not an AppImage");
    case FFI::FfiAppImageInstallResult::WriteFailed:
        return Error::from_string_literal("Unable to write the update in place of the AppImage");
    }
#    else
    switch (FFI::webview_save_windows_update(bytes(m_target.bytes()), bytes(update), bytes(m_sha256sum.bytes()))) {
    case FFI::FfiWindowsUpdateSaveResult::Saved:
        return {};
    case FFI::FfiWindowsUpdateSaveResult::BadChecksumFile:
        return Error::from_string_literal("The update's checksum file is invalid");
    case FFI::FfiWindowsUpdateSaveResult::ChecksumMismatch:
        return Error::from_string_literal("The downloaded update does not match its checksum");
    case FFI::FfiWindowsUpdateSaveResult::NotAnInstaller:
        return Error::from_string_literal("The downloaded update is not an installer");
    case FFI::FfiWindowsUpdateSaveResult::WriteFailed:
        return Error::from_string_literal("Unable to save the installer of the update");
    }
#    endif
    VERIFY_NOT_REACHED();
}

void SelfUpdater::finish(ErrorOr<void> result)
{
    m_sha256sum.clear();
    if (auto on_finished = move(m_on_finished))
        on_finished(move(result));
}

// RequestServer leaves redirects to its callers, and GitHub's release downloads redirect to where the files are.
// ponytail: no timeout; a request that hangs blocks updates until the next start.
void SelfUpdater::fetch(URL::URL const& url, size_t maximum_size, FetchCallback on_finished, u32 redirect_count)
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
