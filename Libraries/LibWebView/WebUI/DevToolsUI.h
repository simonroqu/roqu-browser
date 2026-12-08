/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/HashMap.h>
#include <AK/Optional.h>
#include <AK/Vector.h>
#include <LibCore/Timer.h>
#include <LibWebCommon/CSS/StyleSheetIdentifier.h>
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

    // Network: the tab's requests, with their response bodies kept here until the panel asks for one.
    void listen_for_network();
    void send_response_body(JsonValue const&);

    // Editing in Elements: the page answers each edit with the node it left (a new one for new HTML or a clone).
    void edit_node(JsonValue const&);

    // Console: completing the input, and the properties of an object to expand.
    void complete(JsonValue const&);
    void load_properties(JsonValue const&);

    // Sources and the debugger.
    void load_sources();
    void load_source(JsonValue const&);
    void debugger_request(JsonValue const&);
    bool m_debugger_attached { false };

    // Accessibility, the page's style sheets, and laying out minified code.
    void load_accessibility();
    void load_style_sheets();
    void pretty_print(JsonValue const&);
    Vector<Web::CSS::StyleSheetIdentifier> m_style_sheets;

    // Storage: the page's cookies, local and session storage, and IndexedDB.
    void load_storage(JsonValue const&);
    void edit_storage(JsonValue const&);

    Optional<u64> m_tab_id;
    bool m_node_picker_active { false };
    // NB: A page can change its DOM many times a second; the panel hears of it at most this often.
    RefPtr<Core::Timer> m_dom_changed_timer;

    struct ResponseBody {
        ByteBuffer data;
        bool truncated { false };
    };
    HashMap<u64, ResponseBody> m_response_bodies;
    Vector<u64> m_response_body_order;
    size_t m_response_bodies_size { 0 };
};

}
