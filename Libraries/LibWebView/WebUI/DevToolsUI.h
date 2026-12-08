/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <LibCore/Timer.h>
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

    // Elements: the tab's DOM tree, the selected node's styles and box, highlighting, and picking a node in the page.
    void load_dom_tree();
    void select_node(JsonValue const&);
    void highlight_node(JsonValue const&);
    void start_node_picker();
    void stop_node_picker();
    void schedule_dom_changed();
    void watch_dom(JsonValue const&);

    Optional<u64> m_tab_id;
    bool m_node_picker_active { false };
    // NB: A page can change its DOM many times a second; the panel hears of it at most this often.
    RefPtr<Core::Timer> m_dom_changed_timer;
};

}
