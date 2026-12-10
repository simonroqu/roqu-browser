/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWebView/DefaultBrowser.h>

namespace WebView {

// personal: Windows lets only the user choose the default browser, in its settings. The installer registers the browser
// there (Meta/CMake/innosetup_register_browser.iss), and making it the default opens the browser's page of them.
class DefaultBrowserWindows final : public DefaultBrowser {
public:
    virtual void refresh() override;
    virtual void make_default(Function<void(MakeDefaultBrowserResult const&)> on_complete) override;
};

}
