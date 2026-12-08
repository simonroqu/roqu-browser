/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <LibWebView/WebUI.h>

namespace WebView {

// personal: about:devtools, Roqu's own DevTools, which the UI docks below a tab. It asks the browser for the inspected
// tab's console through the same calls as the DevTools server (DevToolsDelegate), and takes the tab's console over from
// an external DevTools client while it is open.
class DevToolsUI final : public WebUI {
    WEB_UI(DevToolsUI);

public:
    virtual ~DevToolsUI() override;

private:
    virtual void register_interfaces() override;

    void attach(JsonValue const&);
    void detach();
    void evaluate(JsonValue const&);

    Optional<u64> m_tab_id;
};

}
