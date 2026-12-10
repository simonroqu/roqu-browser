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
#include <AK/Weakable.h>
#include <LibRequests/Forward.h>
#include <LibURL/URL.h>
#include <LibWebView/Export.h>

namespace WebView {

#if defined(AK_OS_LINUX) && defined(LADYBIRD_HAS_UPDATE_CHECK)

// Downloads the AppImage of a newer release from Roqu's GitHub releases and puts it in place of the one that runs, which
// the next start then runs.
class WEBVIEW_API AppImageUpdater : public Weakable<AppImageUpdater> {
public:
    // The AppImage that this browser runs from, if it runs from one that it may replace.
    static Optional<ByteString> replaceable_appimage();

    void install(ByteString appimage, String version, Function<void(ErrorOr<void>)> on_finished);

    bool is_installing() const { return static_cast<bool>(m_on_finished); }
    Optional<String> const& installed_version() const { return m_installed_version; }

private:
    using FetchCallback = Function<void(ErrorOr<ByteBuffer>)>;
    void fetch(URL::URL const&, size_t maximum_size, FetchCallback, u32 redirect_count = 0);
    void finish(ErrorOr<void>);

    ByteString m_appimage;
    String m_version;
    ByteBuffer m_sha256sum;
    Function<void(ErrorOr<void>)> m_on_finished;
    Optional<String> m_installed_version;
    RefPtr<Requests::Request> m_request;
};

#endif

}
