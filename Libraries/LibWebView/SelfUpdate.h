/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/Function.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <AK/Weakable.h>
#include <LibRequests/Forward.h>
#include <LibURL/URL.h>
#include <LibWebView/Export.h>

#if (defined(AK_OS_LINUX) || defined(AK_OS_WINDOWS)) && defined(LADYBIRD_HAS_UPDATE_CHECK)
#    define ROQU_HAS_SELF_UPDATE
#endif

namespace WebView {

#if defined(ROQU_HAS_SELF_UPDATE)

// personal: Downloads a newer release from Roqu's GitHub releases. On Linux, it puts the release's AppImage in place of
// the one that runs, which the next start runs. On Windows, it saves the release's installer, which the browser runs as
// it restarts; the installer waits for the browser to end, installs over it and starts it again.
class WEBVIEW_API SelfUpdater : public Weakable<SelfUpdater> {
public:
    // The file that the update goes to, if this browser can update itself: the AppImage that it runs from, or the
    // installer to run on Windows.
    static Optional<ByteString> update_target();

#    if defined(AK_OS_WINDOWS)
    // What runs the saved installer so that it updates this browser and starts it again.
    static ByteString windows_installer_path();
    static Vector<ByteString> windows_installer_arguments();
#    endif

    void install(ByteString target, String version, Function<void(ErrorOr<void>)> on_finished);

    bool is_installing() const { return static_cast<bool>(m_on_finished); }
    Optional<String> const& installed_version() const { return m_installed_version; }

private:
    using FetchCallback = Function<void(ErrorOr<ByteBuffer>)>;
    void fetch(URL::URL const&, size_t maximum_size, FetchCallback, u32 redirect_count = 0);
    void finish(ErrorOr<void>);
    ErrorOr<void> put_in_place(ReadonlyBytes update);

    ByteString m_target;
    String m_version;
    ByteBuffer m_sha256sum;
    Function<void(ErrorOr<void>)> m_on_finished;
    Optional<String> m_installed_version;
    RefPtr<Requests::Request> m_request;
};

#endif

}
