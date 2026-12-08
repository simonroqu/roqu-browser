/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/Utf8View.h>
#include <LibDevTools/Actors/TabActor.h>
#include <LibRequests/NetworkError.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/WebView/Attribute.h>
#include <LibWebCommon/WebView/ConsoleOutput.h>
#include <LibWebCommon/WebView/DOMNodeProperties.h>
#include <LibWebCommon/WebView/Debugger.h>
#include <LibWebCommon/WebView/Mutation.h>
#include <LibWebView/Application.h>
#include <LibWebView/ViewImplementation.h>
#include <LibWebView/WebUI/DevToolsUI.h>

#include <RustFFI.h>

namespace WebView {

// NB: The browser implements these for the DevTools server, privately; they're public on the interface.
static DevTools::DevToolsDelegate const& delegate()
{
    return Application::the();
}

// NB: Cookies and storage are those of the tab's page, which they find by its URL.
static DevTools::TabDescription tab_description(u64 tab_id)
{
    DevTools::TabDescription description { .id = tab_id, .title = {}, .url = {} };
    if (auto view = ViewImplementation::find_view_by_id(tab_id); view.has_value()) {
        description.url = view->url().to_string();
        description.title = view->title().to_well_formed_utf8();
    }
    return description;
}

DevToolsUI::~DevToolsUI()
{
    detach();
}

void DevToolsUI::register_interfaces()
{
    register_interface("attach"sv, [this](auto const& data) {
        attach(data);
    });
    register_interface("evaluate"sv, [this](auto const& data) {
        evaluate(data);
    });
    register_interface("loadDomTree"sv, [this](auto const&) {
        load_dom_tree();
    });
    register_interface("selectNode"sv, [this](auto const& data) {
        select_node(data);
    });
    register_interface("highlightNode"sv, [this](auto const& data) {
        highlight_node(data);
    });
    register_interface("startNodePicker"sv, [this](auto const&) {
        start_node_picker();
    });
    register_interface("stopNodePicker"sv, [this](auto const&) {
        stop_node_picker();
    });
    // NB: Only while the Elements panel shows: every change of the page's DOM comes over IPC while someone listens.
    register_interface("watchDom"sv, [this](auto const& data) {
        watch_dom(data);
    });
    register_interface("setDock"sv, [](auto const& data) {
        if (data.is_string())
            Application::settings().set_devtools_dock(data.as_string());
    });
    register_interface("loadStorage"sv, [this](auto const& data) {
        load_storage(data);
    });
    register_interface("editStorage"sv, [this](auto const& data) {
        edit_storage(data);
    });
    register_interface("loadAccessibility"sv, [this](auto const&) {
        load_accessibility();
    });
    register_interface("loadStyleSheets"sv, [this](auto const&) {
        load_style_sheets();
    });
    register_interface("loadStyleSheet"sv, [this](auto const& data) {
        if (auto index = data.template get_integer<size_t>(); m_tab_id.has_value() && index.has_value() && *index < m_style_sheets.size())
            delegate().retrieve_style_sheet_source(tab_description(*m_tab_id), m_style_sheets[*index]);
    });
    register_interface("prettyPrint"sv, [this](auto const& data) {
        pretty_print(data);
    });
    register_interface("loadSources"sv, [this](auto const&) {
        load_sources();
    });
    register_interface("loadSource"sv, [this](auto const& data) {
        load_source(data);
    });
    register_interface("debugger"sv, [this](auto const& data) {
        debugger_request(data);
    });
    // NB: The browser puts it on the clipboard, which a page can't do without a click of its own.
    register_interface("copyText"sv, [](auto const& data) {
        if (data.is_string())
            Application::the().set_clipboard_text(data.as_string());
    });
    register_interface("complete"sv, [this](auto const& data) {
        complete(data);
    });
    register_interface("properties"sv, [this](auto const& data) {
        load_properties(data);
    });
    register_interface("editNode"sv, [this](auto const& data) {
        edit_node(data);
    });
    register_interface("loadResponseBody"sv, [this](auto const& data) {
        send_response_body(data);
    });
    register_interface("reloadPage"sv, [this](auto const&) {
        if (m_tab_id.has_value())
            delegate().reload_tab(tab_description(*m_tab_id), false);
    });
}

static StringView level_name(JS::ConsoleLogLevel level)
{
    switch (level) {
    case JS::ConsoleLogLevel::Assert:
    case JS::ConsoleLogLevel::Error:
        return "error"sv;
    case JS::ConsoleLogLevel::CountReset:
    case JS::ConsoleLogLevel::Warn:
        return "warn"sv;
    case JS::ConsoleLogLevel::Debug:
        return "debug"sv;
    case JS::ConsoleLogLevel::Info:
        return "info"sv;
    case JS::ConsoleLogLevel::Group:
        return "group"sv;
    case JS::ConsoleLogLevel::GroupCollapsed:
        return "groupCollapsed"sv;
    case JS::ConsoleLogLevel::Table:
        return "table"sv;
    case JS::ConsoleLogLevel::Dir:
    case JS::ConsoleLogLevel::DirXML:
        return "dir"sv;
    default:
        return "log"sv;
    }
}

static JsonObject serialize_frame(StackFrame const& frame)
{
    JsonObject object;
    if (frame.function.has_value())
        object.set("function"sv, *frame.function);
    if (frame.file.has_value())
        object.set("file"sv, *frame.file);
    if (frame.line.has_value())
        object.set("line"sv, static_cast<i64>(*frame.line));
    if (frame.column.has_value())
        object.set("column"sv, static_cast<i64>(*frame.column));
    return object;
}

static JsonArray serialize_frames(Vector<StackFrame> const& frames)
{
    JsonArray array;
    for (auto const& frame : frames)
        array.must_append(serialize_frame(frame));
    return array;
}

// A console message as the page shows it. Arguments stay in the grip form the page sends (as the DevTools server
// passes them on): a primitive as itself, an object as {type, class, preview…}.
static JsonObject serialize_console_output(ConsoleOutput const& console_output)
{
    JsonObject message;
    message.set("time"sv, console_output.timestamp.milliseconds_since_epoch());
    console_output.output.visit(
        [&](ConsoleLog const& log) {
            message.set("kind"sv, "log"sv);
            message.set("level"sv, level_name(log.level));
            JsonArray arguments;
            for (auto const& argument : log.arguments)
                arguments.must_append(argument);
            message.set("arguments"sv, move(arguments));
            if (log.location.has_value())
                message.set("location"sv, serialize_frame(*log.location));
        },
        [&](ConsoleError const& error) {
            message.set("kind"sv, "error"sv);
            message.set("name"sv, error.name);
            message.set("message"sv, error.message);
            message.set("inPromise"sv, error.inside_promise);
            message.set("stack"sv, serialize_frames(error.trace));
        },
        [&](ConsoleTrace const& trace) {
            message.set("kind"sv, "trace"sv);
            message.set("label"sv, trace.label);
            message.set("stack"sv, serialize_frames(trace.stack));
        },
        [&](ConsoleGroupEnd const&) {
            message.set("kind"sv, "groupEnd"sv);
        });
    return message;
}

static JsonObject serialize_value(DebuggerValue const& value)
{
    JsonObject object;
    switch (value.type) {
    case DebuggerValueType::Undefined:
        object.set("type"sv, "undefined"sv);
        break;
    case DebuggerValueType::Null:
        object.set("type"sv, "null"sv);
        break;
    case DebuggerValueType::Boolean:
        object.set("type"sv, "boolean"sv);
        object.set("value"sv, value.boolean_value);
        break;
    case DebuggerValueType::Number:
        object.set("type"sv, "number"sv);
        object.set("value"sv, value.number_value);
        break;
    case DebuggerValueType::String:
        object.set("type"sv, "string"sv);
        object.set("value"sv, value.text.to_utf8());
        break;
    case DebuggerValueType::BigInt:
        object.set("type"sv, "bigint"sv);
        object.set("value"sv, value.text.to_utf8());
        break;
    case DebuggerValueType::Object:
        object.set("type"sv, "object"sv);
        object.set("class"sv, value.object_class);
        object.set("objectId"sv, value.object_id);
        object.set("value"sv, value.text.to_utf8());
        object.set("grip"sv, value.grip_fields);
        break;
    case DebuggerValueType::Uninitialized:
        object.set("type"sv, "uninitialized"sv);
        break;
    }
    return object;
}

// NB: The tab's console has one listener. While this page is open it is that listener, which an external DevTools
//     client gets back once it connects to the tab again.
void DevToolsUI::attach(JsonValue const& data)
{
    if (!data.is_number())
        return;
    auto tab_id = data.get_integer<u64>();
    if (!tab_id.has_value() || !ViewImplementation::find_view_by_id(*tab_id).has_value()) {
        async_send_message("attachFailed"sv, "The tab to inspect is gone."_string);
        return;
    }
    detach();
    m_tab_id = *tab_id;

    auto const& application = delegate();
    auto description = tab_description(*tab_id);
    application.did_connect_devtools_client(description);
    application.listen_for_console_messages(description, [weak_this = make_weak_ptr<DevToolsUI>()](ConsoleOutput console_output) {
        if (auto self = weak_this.strong_ref())
            self->async_send_message("consoleMessage"sv, serialize_console_output(console_output));
    });
    application.start_sending_console_output(description, true, true);

    application.listen_for_dom_properties(description, [weak_this = make_weak_ptr<DevToolsUI>()](DOMNodeProperties properties) {
        auto self = weak_this.strong_ref();
        if (!self)
            return;
        JsonObject message;
        switch (properties.type) {
        case DOMNodeProperties::Type::AppliedStyleRules:
            message.set("type"sv, "rules"sv);
            break;
        case DOMNodeProperties::Type::ComputedStyle:
            message.set("type"sv, "computed"sv);
            break;
        case DOMNodeProperties::Type::Layout:
            message.set("type"sv, "layout"sv);
            break;
        case DOMNodeProperties::Type::UsedFonts:
            message.set("type"sv, "fonts"sv);
            break;
        }
        message.set("properties"sv, move(properties.properties));
        self->async_send_message("nodeProperties"sv, move(message));
    });
    listen_for_network();

    // NB: "Inspect Element" shows in the page's context menu while someone listens for it.
    application.listen_for_inspect_element_requests(description, [weak_this = make_weak_ptr<DevToolsUI>()](Web::UniqueNodeID node_id) {
        if (auto self = weak_this.strong_ref())
            self->async_send_message("inspectElement"sv, node_id.value());
    });

    auto view = ViewImplementation::find_view_by_id(*tab_id);
    JsonObject tab;
    tab.set("url"sv, view->url().to_string());
    tab.set("dock"sv, Application::settings().devtools_dock());
    async_send_message("attached"sv, move(tab));
}

void DevToolsUI::detach()
{
    auto tab_id = exchange(m_tab_id, {});
    if (!tab_id.has_value() || !ViewImplementation::find_view_by_id(*tab_id).has_value())
        return;
    auto description = tab_description(*tab_id);
    if (exchange(m_node_picker_active, false))
        delegate().stop_node_picker(description);
    if (m_dom_changed_timer)
        m_dom_changed_timer->stop();
    delegate().clear_highlighted_dom_node(description);
    delegate().clear_inspected_dom_node(description);
    delegate().stop_listening_for_inspect_element_requests(description);
    delegate().stop_listening_for_dom_mutations(description);
    delegate().stop_listening_for_dom_properties(description);
    if (exchange(m_debugger_attached, false))
        delegate().detach_debugger(description);
    delegate().stop_listening_for_sources(description);
    delegate().stop_listening_for_style_sheet_sources(description);
    m_style_sheets.clear();
    delegate().stop_listening_for_console_messages(description);
    delegate().stop_listening_for_network_events(description);
    delegate().stop_listening_for_navigation_events(description);
    m_response_bodies.clear();
    m_response_body_order.clear();
    m_response_bodies_size = 0;
    delegate().did_disconnect_devtools_client(description);
}

// A string runs as the console's input; {code, tag} runs for another panel (editing a CSS rule), whose answer goes back
// as "evaluatedFor" with the tag rather than to the console.
void DevToolsUI::evaluate(JsonValue const& data)
{
    if (!m_tab_id.has_value())
        return;
    if (data.is_object()) {
        auto code = data.as_object().get_string("code"sv).value_or({});
        auto tag = data.as_object().get_string("tag"sv).value_or({});
        delegate().evaluate_javascript(tab_description(*m_tab_id), code, [weak_this = make_weak_ptr<DevToolsUI>(), tag](ErrorOr<DebuggerValue> result) {
            auto self = weak_this.strong_ref();
            if (!self)
                return;
            JsonObject reply;
            reply.set("tag"sv, tag);
            if (result.is_error())
                reply.set("error"sv, MUST(String::formatted("{}", result.error())));
            else
                reply.set("value"sv, serialize_value(result.value()));
            self->async_send_message("evaluatedFor"sv, move(reply));
        });
        return;
    }
    if (!data.is_string())
        return;
    delegate().evaluate_javascript(tab_description(*m_tab_id), data.as_string(), [weak_this = make_weak_ptr<DevToolsUI>()](ErrorOr<DebuggerValue> result) {
        auto self = weak_this.strong_ref();
        if (!self)
            return;
        JsonObject reply;
        if (result.is_error())
            reply.set("error"sv, MUST(String::formatted("{}", result.error())));
        else
            reply.set("value"sv, serialize_value(result.value()));
        self->async_send_message("evaluated"sv, move(reply));
    });
}

void DevToolsUI::load_dom_tree()
{
    if (!m_tab_id.has_value())
        return;
    delegate().inspect_tab(tab_description(*m_tab_id), [weak_this = make_weak_ptr<DevToolsUI>()](ErrorOr<JsonValue> tree) {
        auto self = weak_this.strong_ref();
        if (!self)
            return;
        if (tree.is_error())
            self->async_send_message("domTreeFailed"sv, MUST(String::formatted("{}", tree.error())));
        else
            self->async_send_message("domTree"sv, tree.release_value());
    });
}

static Optional<Web::UniqueNodeID> node_id_of(JsonValue const& data)
{
    if (auto id = data.get_integer<i64>(); id.has_value())
        return Web::UniqueNodeID { *id };
    return {};
}

// The answers come through the DOM properties listener, one message for each type.
// {id, browserStyles}: with browserStyles, the browser's own rules show among the applied ones.
void DevToolsUI::select_node(JsonValue const& data)
{
    auto node_id = data.is_object() ? node_id_of(data.as_object().get("id"sv).value_or({})) : node_id_of(data);
    if (!m_tab_id.has_value() || !node_id.has_value())
        return;
    auto description = tab_description(*m_tab_id);
    JsonObject rule_options;
    if (data.is_object() && data.as_object().get_bool("browserStyles"sv).value_or(false))
        rule_options.set("filter"sv, "ua"sv);
    delegate().inspect_dom_node(description, DOMNodeProperties::Type::Layout, *node_id, {});
    delegate().inspect_dom_node(description, DOMNodeProperties::Type::AppliedStyleRules, *node_id, {}, move(rule_options));
    delegate().inspect_dom_node(description, DOMNodeProperties::Type::ComputedStyle, *node_id, {});
}

void DevToolsUI::highlight_node(JsonValue const& data)
{
    if (!m_tab_id.has_value())
        return;
    auto description = tab_description(*m_tab_id);
    if (auto node_id = node_id_of(data); node_id.has_value())
        delegate().highlight_dom_node(description, *node_id, {});
    else
        delegate().clear_highlighted_dom_node(description);
}

void DevToolsUI::start_node_picker()
{
    if (!m_tab_id.has_value())
        return;
    m_node_picker_active = true;
    delegate().start_node_picker(tab_description(*m_tab_id), [weak_this = make_weak_ptr<DevToolsUI>()](DevTools::DevToolsDelegate::NodePickerEvent event) {
        auto self = weak_this.strong_ref();
        if (!self)
            return;
        JsonObject message;
        switch (event.type) {
        case DevTools::DevToolsDelegate::NodePickerEvent::Type::Hovered:
            message.set("type"sv, "hovered"sv);
            break;
        case DevTools::DevToolsDelegate::NodePickerEvent::Type::Picked:
            message.set("type"sv, "picked"sv);
            self->m_node_picker_active = false;
            break;
        case DevTools::DevToolsDelegate::NodePickerEvent::Type::Previewed:
            message.set("type"sv, "previewed"sv);
            break;
        case DevTools::DevToolsDelegate::NodePickerEvent::Type::Canceled:
            message.set("type"sv, "canceled"sv);
            self->m_node_picker_active = false;
            break;
        }
        if (event.node_id.has_value())
            message.set("nodeId"sv, event.node_id->value());
        self->async_send_message("nodePicker"sv, move(message));
    });
}

void DevToolsUI::stop_node_picker()
{
    if (!m_tab_id.has_value() || !exchange(m_node_picker_active, false))
        return;
    delegate().stop_node_picker(tab_description(*m_tab_id));
}

void DevToolsUI::schedule_dom_changed()
{
    if (!m_dom_changed_timer) {
        m_dom_changed_timer = Core::Timer::create_single_shot(AK::Duration::from_milliseconds(500), [weak_this = make_weak_ptr<DevToolsUI>()] {
            if (auto self = weak_this.strong_ref())
                self->async_send_message("domChanged"sv, JsonValue {});
        });
    }
    if (!m_dom_changed_timer->is_active())
        m_dom_changed_timer->start();
}

void DevToolsUI::watch_dom(JsonValue const& data)
{
    if (!m_tab_id.has_value() || !data.is_bool())
        return;
    auto description = tab_description(*m_tab_id);
    if (data.as_bool()) {
        delegate().listen_for_dom_mutations(description, [weak_this = make_weak_ptr<DevToolsUI>()](Mutation) {
            if (auto self = weak_this.strong_ref())
                self->schedule_dom_changed();
        });
    } else {
        delegate().stop_listening_for_dom_mutations(description);
    }
}

// What the panel keeps of a response body; the rest only counts.
static constexpr size_t maximum_response_body_size = 2 * MiB;
static constexpr size_t maximum_response_bodies_size = 64 * MiB;

static JsonArray serialize_headers(Vector<HTTP::Header> const& headers)
{
    JsonArray array;
    for (auto const& header : headers) {
        JsonArray pair;
        pair.must_append(String::from_utf8_with_replacement_character(header.name));
        pair.must_append(String::from_utf8_with_replacement_character(header.value));
        array.must_append(move(pair));
    }
    return array;
}

void DevToolsUI::listen_for_network()
{
    auto description = tab_description(*m_tab_id);
    delegate().listen_for_network_events(
        description,
        [weak_this = make_weak_ptr<DevToolsUI>()](DevTools::DevToolsDelegate::NetworkRequestData request) {
            auto self = weak_this.strong_ref();
            if (!self)
                return;
            JsonObject message;
            message.set("id"sv, request.request_id);
            message.set("url"sv, request.url);
            message.set("method"sv, request.method);
            message.set("start"sv, request.start_time.milliseconds_since_epoch());
            message.set("requestHeaders"sv, serialize_headers(request.request_headers));
            message.set("requestBodySize"sv, request.request_body.size());
            // A form or JSON body shows as text; a big or binary one only by its size.
            if (!request.request_body.is_empty() && request.request_body.size() <= 64 * KiB && Utf8View { StringView { request.request_body.bytes() } }.validate())
                message.set("requestBody"sv, MUST(String::from_utf8(StringView { request.request_body.bytes() })));
            if (request.initiator_type.has_value())
                message.set("initiator"sv, *request.initiator_type);
            message.set("isNavigation"sv, request.is_navigation_request);
            self->async_send_message("networkRequest"sv, move(message));
        },
        [weak_this = make_weak_ptr<DevToolsUI>()](DevTools::DevToolsDelegate::NetworkResponseData response) {
            auto self = weak_this.strong_ref();
            if (!self)
                return;
            JsonObject message;
            message.set("id"sv, response.request_id);
            message.set("status"sv, response.status_code);
            if (response.reason_phrase.has_value())
                message.set("statusText"sv, *response.reason_phrase);
            message.set("responseHeaders"sv, serialize_headers(response.response_headers));
            switch (response.cache_state) {
            case Requests::CacheState::NotCached:
                message.set("cache"sv, "network"sv);
                break;
            case Requests::CacheState::Local:
                message.set("cache"sv, "cache"sv);
                break;
            case Requests::CacheState::Validated:
                message.set("cache"sv, "validated"sv);
                break;
            }
            self->async_send_message("networkResponse"sv, move(message));
        },
        [weak_this = make_weak_ptr<DevToolsUI>()](u64 request_id, ByteBuffer data) {
            auto self = weak_this.strong_ref();
            if (!self)
                return;
            auto& body = self->m_response_bodies.ensure(request_id, [&] {
                self->m_response_body_order.append(request_id);
                return ResponseBody {};
            });
            auto room = maximum_response_body_size - min(body.data.size(), maximum_response_body_size);
            if (data.size() > room)
                body.truncated = true;
            auto kept = min(room, data.size());
            body.data.append(data.bytes().trim(kept));
            self->m_response_bodies_size += kept;
            // The oldest bodies go first once all of them would take too much memory.
            while (self->m_response_bodies_size > maximum_response_bodies_size && !self->m_response_body_order.is_empty()) {
                auto oldest = self->m_response_body_order.take_first();
                if (auto removed = self->m_response_bodies.take(oldest); removed.has_value())
                    self->m_response_bodies_size -= removed->data.size();
            }
        },
        [weak_this = make_weak_ptr<DevToolsUI>()](DevTools::DevToolsDelegate::NetworkRequestCompleteData complete) {
            auto self = weak_this.strong_ref();
            if (!self)
                return;
            JsonObject message;
            message.set("id"sv, complete.request_id);
            message.set("size"sv, complete.body_size);
            auto const& timing = complete.timing_info;
            message.set("transferSize"sv, timing.encoded_body_size);
            JsonObject timing_object;
            timing_object.set("dnsStart"sv, timing.domain_lookup_start_microseconds);
            timing_object.set("dnsEnd"sv, timing.domain_lookup_end_microseconds);
            timing_object.set("connectStart"sv, timing.connect_start_microseconds);
            timing_object.set("connectEnd"sv, timing.connect_end_microseconds);
            timing_object.set("secureConnectStart"sv, timing.secure_connect_start_microseconds);
            timing_object.set("requestStart"sv, timing.request_start_microseconds);
            timing_object.set("responseStart"sv, timing.response_start_microseconds);
            timing_object.set("responseEnd"sv, timing.response_end_microseconds);
            message.set("timing"sv, move(timing_object));
            if (complete.network_error.has_value())
                message.set("error"sv, Requests::network_error_to_string(*complete.network_error));
            self->async_send_message("networkFinished"sv, move(message));
        });

    delegate().listen_for_navigation_events(
        description,
        [weak_this = make_weak_ptr<DevToolsUI>()](String url) {
            auto self = weak_this.strong_ref();
            if (!self)
                return;
            // A new page starts a new list, as in other browsers.
            self->m_response_bodies.clear();
            self->m_response_body_order.clear();
            self->m_response_bodies_size = 0;
            self->async_send_message("navigationStarted"sv, url);
        },
        [weak_this = make_weak_ptr<DevToolsUI>()](String url, String title) {
            auto self = weak_this.strong_ref();
            if (!self)
                return;
            JsonObject message;
            message.set("url"sv, url);
            message.set("title"sv, title);
            self->async_send_message("navigationFinished"sv, move(message));
        });
}

// The body as text if it is UTF-8, as a data URL if it is an image, and otherwise only its size.
void DevToolsUI::send_response_body(JsonValue const& data)
{
    if (!data.is_object())
        return;
    auto request_id = data.as_object().get_integer<u64>("id"sv);
    Optional<String> mime_type;
    if (auto type = data.as_object().get_string("mimeType"sv); type.has_value())
        mime_type = *type;
    if (!request_id.has_value())
        return;
    JsonObject reply;
    reply.set("id"sv, *request_id);
    auto body = m_response_bodies.get(*request_id);
    if (!body.has_value()) {
        reply.set("missing"sv, true);
        async_send_message("responseBody"sv, move(reply));
        return;
    }
    reply.set("size"sv, body->data.size());
    reply.set("truncated"sv, body->truncated);
    auto bytes = StringView { body->data.bytes() };
    if (mime_type.has_value() && mime_type->starts_with_bytes("image/"sv) && !body->truncated)
        reply.set("dataURL"sv, MUST(String::formatted("data:{};base64,{}", *mime_type, MUST(encode_base64(body->data.bytes())))));
    else if (Utf8View { bytes }.validate())
        reply.set("text"sv, MUST(String::from_utf8(bytes)));
    async_send_message("responseBody"sv, move(reply));
}

static Vector<Attribute> attributes_of(JsonObject const& request)
{
    Vector<Attribute> attributes;
    if (auto list = request.get_array("attributes"sv); list.has_value()) {
        list->for_each([&](JsonValue const& entry) {
            if (!entry.is_object())
                return;
            auto name = entry.as_object().get_string("name"sv);
            auto value = entry.as_object().get_string("value"sv);
            if (name.has_value() && !name->is_empty())
                attributes.append({ Utf16FlyString::from_utf8(*name), Utf16String::from_utf8(value.value_or({})) });
        });
    }
    return attributes;
}

void DevToolsUI::edit_node(JsonValue const& data)
{
    if (!m_tab_id.has_value() || !data.is_object())
        return;
    auto const& request = data.as_object();
    auto action = request.get_string("action"sv);
    auto node_id = request.get_integer<i64>("id"sv);
    if (!action.has_value() || !node_id.has_value())
        return;
    auto description = tab_description(*m_tab_id);
    Web::UniqueNodeID node { *node_id };

    if (*action == "getOuterHtml"sv) {
        delegate().get_dom_node_outer_html(description, node, [weak_this = make_weak_ptr<DevToolsUI>(), id = *node_id](ErrorOr<String> html) {
            auto self = weak_this.strong_ref();
            if (!self)
                return;
            JsonObject reply;
            reply.set("id"sv, id);
            if (html.is_error())
                reply.set("error"sv, MUST(String::formatted("{}", html.error())));
            else
                reply.set("html"sv, html.release_value());
            self->async_send_message("outerHtml"sv, move(reply));
        });
        return;
    }

    auto on_complete = [weak_this = make_weak_ptr<DevToolsUI>(), action = *action](ErrorOr<Web::UniqueNodeID> result) {
        auto self = weak_this.strong_ref();
        if (!self)
            return;
        JsonObject reply;
        reply.set("action"sv, action);
        if (result.is_error())
            reply.set("error"sv, MUST(String::formatted("{}", result.error())));
        else
            reply.set("id"sv, result.value().value());
        self->async_send_message("nodeEdited"sv, move(reply));
    };

    auto text = request.get_string("value"sv).value_or({});
    if (*action == "setOuterHtml"sv)
        delegate().set_dom_node_outer_html(description, node, text, move(on_complete));
    else if (*action == "setText"sv)
        delegate().set_dom_node_text(description, node, text, move(on_complete));
    else if (*action == "setTag"sv && !text.is_empty())
        delegate().set_dom_node_tag(description, node, Utf16FlyString::from_utf8(text), move(on_complete));
    else if (*action == "replaceAttribute"sv)
        delegate().replace_dom_node_attribute(description, node, Utf16FlyString::from_utf8(request.get_string("name"sv).value_or({})), attributes_of(request), move(on_complete));
    else if (*action == "addAttributes"sv)
        delegate().add_dom_node_attributes(description, node, attributes_of(request), move(on_complete));
    else if (*action == "clone"sv)
        delegate().clone_dom_node(description, node, move(on_complete));
    else if (*action == "remove"sv)
        delegate().remove_dom_node(description, node, move(on_complete));
}

static JsonObject serialize_cookie(HTTP::Cookie::Cookie const& cookie)
{
    JsonObject object;
    object.set("name"sv, cookie.name);
    object.set("value"sv, cookie.value);
    object.set("domain"sv, cookie.domain);
    object.set("path"sv, cookie.path);
    object.set("expires"sv, cookie.persistent ? JsonValue { cookie.expiry_time.milliseconds_since_epoch() } : JsonValue {});
    object.set("secure"sv, cookie.secure);
    object.set("httpOnly"sv, cookie.http_only);
    object.set("hostOnly"sv, cookie.host_only);
    object.set("sameSite"sv, HTTP::Cookie::same_site_to_string(cookie.same_site));
    object.set("partitionKey"sv, cookie.partition_key.to_utf8());
    object.set("created"sv, cookie.creation_time.milliseconds_since_epoch());
    object.set("lastAccess"sv, cookie.last_access_time.milliseconds_since_epoch());
    return object;
}

static HTTP::Cookie::Cookie cookie_from_json(JsonObject const& object)
{
    HTTP::Cookie::Cookie cookie;
    cookie.name = object.get_string("name"sv).value_or({});
    cookie.value = object.get_string("value"sv).value_or({});
    cookie.domain = object.get_string("domain"sv).value_or({});
    cookie.path = object.get_string("path"sv).value_or("/"_string);
    cookie.secure = object.get_bool("secure"sv).value_or(false);
    cookie.http_only = object.get_bool("httpOnly"sv).value_or(false);
    cookie.host_only = object.get_bool("hostOnly"sv).value_or(true);
    cookie.same_site = HTTP::Cookie::same_site_from_string(object.get_string("sameSite"sv).value_or({}));
    cookie.partition_key = Utf16String::from_utf8(object.get_string("partitionKey"sv).value_or({}));
    auto now = UnixDateTime::now();
    cookie.creation_time = now;
    cookie.last_access_time = now;
    if (auto expires = object.get_double_with_precision_loss("expires"sv); expires.has_value()) {
        cookie.persistent = true;
        cookie.expiry_time = UnixDateTime::from_milliseconds_since_epoch(static_cast<i64>(*expires));
    }
    return cookie;
}

static Optional<Web::StorageAPI::StorageEndpointType> storage_type_of(StringView kind)
{
    if (kind == "local"sv)
        return Web::StorageAPI::StorageEndpointType::LocalStorage;
    if (kind == "session"sv)
        return Web::StorageAPI::StorageEndpointType::SessionStorage;
    return {};
}

// The page's storage of one kind: its cookies (all of the jar's; the panel keeps the page's site's), its local or
// session storage, or its IndexedDB databases. An object asks for the records of an IndexedDB object store instead:
// {host, path, offset}, 50 at a time.
void DevToolsUI::load_storage(JsonValue const& data)
{
    if (!m_tab_id.has_value())
        return;
    auto description = tab_description(*m_tab_id);

    if (data.is_object()) {
        auto const& request = data.as_object();
        auto path = request.get_string("path"sv).value_or({});
        JsonArray names;
        names.must_append(path);
        JsonObject options;
        options.set("offset"sv, request.get_integer<u64>("offset"sv).value_or(0));
        delegate().inspect_indexed_database_objects(description, request.get_string("host"sv).value_or({}), move(names), move(options),
            [weak_this = make_weak_ptr<DevToolsUI>(), path](ErrorOr<JsonObject> result) {
                auto self = weak_this.strong_ref();
                if (!self)
                    return;
                JsonObject reply;
                reply.set("path"sv, path);
                if (result.is_error())
                    reply.set("error"sv, MUST(String::formatted("{}", result.error())));
                else
                    reply.set("result"sv, result.release_value());
                self->async_send_message("indexedDBRecords"sv, move(reply));
            });
        return;
    }
    if (!data.is_string())
        return;

    auto kind = data.as_string();
    auto send = [weak_this = make_weak_ptr<DevToolsUI>(), kind](JsonValue items, Optional<String> error = {}) {
        auto self = weak_this.strong_ref();
        if (!self)
            return;
        JsonObject reply;
        reply.set("kind"sv, kind);
        reply.set("items"sv, move(items));
        if (error.has_value())
            reply.set("error"sv, *error);
        self->async_send_message("storage"sv, move(reply));
    };

    if (kind == "cookies"sv) {
        JsonArray cookies;
        for (auto const& cookie : delegate().cookies(description))
            cookies.must_append(serialize_cookie(cookie));
        send(move(cookies));
    } else if (auto type = storage_type_of(kind); type.has_value()) {
        delegate().inspect_storage(description, *type, [send = move(send)](auto result) mutable {
            if (result.is_error()) {
                send(JsonArray {}, MUST(String::formatted("{}", result.error())));
                return;
            }
            JsonArray items;
            for (auto const& item : result.value()) {
                JsonArray pair;
                pair.must_append(item.name);
                pair.must_append(item.value);
                items.must_append(move(pair));
            }
            send(move(items));
        });
    } else if (kind == "indexeddb"sv) {
        delegate().inspect_indexed_database_storage(description, [send = move(send)](ErrorOr<JsonObject> result) mutable {
            if (result.is_error())
                send(JsonObject {}, MUST(String::formatted("{}", result.error())));
            else
                send(result.release_value());
        });
    }
}

void DevToolsUI::edit_storage(JsonValue const& data)
{
    if (!m_tab_id.has_value() || !data.is_object())
        return;
    auto const& request = data.as_object();
    auto action = request.get_string("action"sv).value_or({});
    auto description = tab_description(*m_tab_id);
    auto origin = URL::Parser::basic_parse(description.url).map([](auto const& url) { return url.origin().serialize(); }).value_or({});
    ErrorOr<void> result {};

    if (action == "setCookie"sv) {
        auto cookie = request.get_object("cookie"sv);
        auto old_cookie = request.get_object("old"sv);
        if (cookie.has_value())
            result = delegate().set_cookie(description, old_cookie.has_value() ? Optional<HTTP::Cookie::Cookie> { cookie_from_json(*old_cookie) } : Optional<HTTP::Cookie::Cookie> {}, cookie_from_json(*cookie));
    } else if (action == "deleteCookies"sv) {
        Vector<HTTP::Cookie::Cookie> cookies;
        if (auto list = request.get_array("cookies"sv); list.has_value()) {
            list->for_each([&](JsonValue const& entry) {
                if (entry.is_object())
                    cookies.append(cookie_from_json(entry.as_object()));
            });
        }
        delegate().delete_cookies(description, move(cookies));
    } else if (auto type = storage_type_of(request.get_string("kind"sv).value_or({})); type.has_value()) {
        auto key = request.get_string("key"sv).value_or({});
        if (action == "setItem"sv) {
            auto set = delegate().set_storage_item(description, *type, origin, key, request.get_string("value"sv).value_or({}));
            if (set.is_error())
                result = set.release_error();
        } else if (action == "removeItem"sv) {
            auto removed = delegate().remove_storage_item(description, *type, origin, key);
            if (removed.is_error())
                result = removed.release_error();
        } else if (action == "clear"sv) {
            result = delegate().clear_storage(description, *type, origin);
        }
    }

    JsonObject reply;
    reply.set("kind"sv, request.get_string("kind"sv).value_or(action.starts_with_bytes("setCookie"sv) || action == "deleteCookies"sv ? "cookies"_string : String {}));
    if (result.is_error())
        reply.set("error"sv, MUST(String::formatted("{}", result.error())));
    async_send_message("storageEdited"sv, move(reply));
}

// What could complete the console's input, as the page's names have it.
void DevToolsUI::complete(JsonValue const& data)
{
    if (!m_tab_id.has_value() || !data.is_string())
        return;
    delegate().complete_console_input(tab_description(*m_tab_id), data.as_string(), [weak_this = make_weak_ptr<DevToolsUI>(), input = data.as_string()](auto result) {
        auto self = weak_this.strong_ref();
        if (!self)
            return;
        JsonObject reply;
        reply.set("input"sv, input);
        if (!result.is_error() && result.value().matches.has_value()) {
            JsonArray matches;
            for (auto const& match : *result.value().matches)
                matches.must_append(match);
            reply.set("matches"sv, move(matches));
            reply.set("matchProp"sv, result.value().match_prop);
        }
        self->async_send_message("completions"sv, move(reply));
    });
}

// The properties of an object the console shows, to expand it.
void DevToolsUI::load_properties(JsonValue const& data)
{
    // A number names an object of the console; {objectId, pause: true} one of the paused debugger.
    auto object_id = data.is_object() ? data.as_object().get_integer<u64>("objectId"sv) : data.get_integer<u64>();
    auto scope = data.is_object() && data.as_object().get_bool("pause"sv).value_or(false) ? DebuggerObjectScope::Pause : DebuggerObjectScope::Console;
    if (!m_tab_id.has_value() || !object_id.has_value())
        return;
    delegate().retrieve_debugger_object_properties(tab_description(*m_tab_id), *object_id, scope,
        [weak_this = make_weak_ptr<DevToolsUI>(), id = *object_id](ErrorOr<DebuggerObjectProperties, String> result) {
            auto self = weak_this.strong_ref();
            if (!self)
                return;
            JsonObject reply;
            reply.set("objectId"sv, id);
            if (result.is_error()) {
                reply.set("error"sv, result.error());
            } else {
                JsonArray properties;
                for (auto const& property : result.value().properties) {
                    JsonObject entry;
                    entry.set("name"sv, property.name.to_utf8());
                    if (property.value.has_value())
                        entry.set("value"sv, serialize_value(*property.value));
                    else if (property.getter.has_value())
                        entry.set("getter"sv, true);
                    properties.must_append(move(entry));
                }
                reply.set("properties"sv, move(properties));
                if (result.value().prototype.has_value())
                    reply.set("prototype"sv, serialize_value(*result.value().prototype));
            }
            self->async_send_message("properties"sv, move(reply));
        });
}

static JsonObject serialize_source(Web::HTML::ScriptRegistryDescription const& source)
{
    JsonObject object;
    object.set("doc"sv, source.id.document_id.value());
    object.set("script"sv, source.id.script_id);
    if (source.url.has_value())
        object.set("url"sv, source.url->to_string());
    object.set("displayUrl"sv, source.display_url.to_utf8());
    object.set("inline"sv, source.is_inline_source);
    object.set("contentType"sv, source.content_type.to_utf8());
    object.set("startLine"sv, source.source_start_line);
    object.set("length"sv, source.source_length);
    return object;
}

static Optional<Web::HTML::ScriptRegistryIdentifier> source_id_of(JsonObject const& object)
{
    auto document = object.get_integer<i64>("doc"sv);
    auto script = object.get_integer<u64>("script"sv);
    if (!document.has_value() || !script.has_value())
        return {};
    return Web::HTML::ScriptRegistryIdentifier { Web::UniqueNodeID { *document }, *script };
}

// The page's scripts, and new ones as they come.
void DevToolsUI::load_sources()
{
    if (!m_tab_id.has_value())
        return;
    auto description = tab_description(*m_tab_id);
    delegate().retrieve_sources(description, [weak_this = make_weak_ptr<DevToolsUI>()](auto result) {
        auto self = weak_this.strong_ref();
        if (!self)
            return;
        JsonArray sources;
        if (!result.is_error()) {
            for (auto const& source : result.value())
                sources.must_append(serialize_source(source));
        }
        self->async_send_message("sources"sv, move(sources));
    });
    delegate().listen_for_sources(description, [weak_this = make_weak_ptr<DevToolsUI>()](Web::HTML::ScriptRegistryDescription source) {
        if (auto self = weak_this.strong_ref())
            self->async_send_message("sourceAdded"sv, serialize_source(source));
    });
}

void DevToolsUI::load_source(JsonValue const& data)
{
    if (!m_tab_id.has_value() || !data.is_object())
        return;
    auto id = source_id_of(data.as_object());
    if (!id.has_value())
        return;
    delegate().retrieve_source(tab_description(*m_tab_id), *id, [weak_this = make_weak_ptr<DevToolsUI>(), doc = id->document_id.value(), script = id->script_id](auto result) {
        auto self = weak_this.strong_ref();
        if (!self)
            return;
        JsonObject reply;
        reply.set("doc"sv, doc);
        reply.set("script"sv, script);
        if (result.is_error()) {
            reply.set("error"sv, MUST(String::formatted("{}", result.error())));
        } else {
            reply.set("contentType"sv, result.value().content_type.to_utf8());
            reply.set("text"sv, result.value().text.to_utf8());
        }
        self->async_send_message("source"sv, move(reply));
    });
}

static StringView pause_reason_name(DebuggerPauseReason reason)
{
    switch (reason) {
    case DebuggerPauseReason::Breakpoint:
        return "breakpoint"sv;
    case DebuggerPauseReason::BreakpointConditionThrown:
        return "breakpointConditionThrown"sv;
    case DebuggerPauseReason::DebuggerStatement:
        return "debuggerStatement"sv;
    case DebuggerPauseReason::Entry:
        return "entry"sv;
    case DebuggerPauseReason::Exception:
        return "exception"sv;
    case DebuggerPauseReason::ResumeLimit:
        return "step"sv;
    }
    VERIFY_NOT_REACHED();
}

static StringView environment_type_name(DebuggerEnvironmentType type)
{
    switch (type) {
    case DebuggerEnvironmentType::Block:
        return "block"sv;
    case DebuggerEnvironmentType::Function:
        return "function"sv;
    case DebuggerEnvironmentType::Object:
        return "object"sv;
    }
    return "block"sv;
}

static Optional<DebuggerBreakpointLocation> breakpoint_location_of(JsonObject const& request)
{
    auto line = request.get_integer<u32>("line"sv);
    if (!line.has_value())
        return {};
    DebuggerBreakpointLocation location;
    location.source_id = source_id_of(request);
    location.filename = Utf16String::from_utf8(request.get_string("url"sv).value_or({}));
    location.line = *line;
    if (auto column = request.get_integer<u32>("column"sv); column.has_value())
        location.column = *column;
    return location;
}

// The debugger: attached while the Sources panel has been open (and until DevTools close), with breakpoints, pausing,
// stepping, the paused frames' scopes, and evaluation in a paused frame.
void DevToolsUI::debugger_request(JsonValue const& data)
{
    if (!m_tab_id.has_value() || !data.is_object())
        return;
    auto const& request = data.as_object();
    auto action = request.get_string("action"sv).value_or({});
    auto description = tab_description(*m_tab_id);
    auto reply_done = [weak_this = make_weak_ptr<DevToolsUI>(), action](ErrorOr<void> result) {
        auto self = weak_this.strong_ref();
        if (!self)
            return;
        JsonObject reply;
        reply.set("action"sv, action);
        if (result.is_error())
            reply.set("error"sv, MUST(String::formatted("{}", result.error())));
        self->async_send_message("debuggerDone"sv, move(reply));
    };

    if (action == "attach"sv) {
        if (exchange(m_debugger_attached, true))
            return;
        delegate().attach_debugger(
            description,
            [weak_this = make_weak_ptr<DevToolsUI>()](DebuggerPause pause) {
                auto self = weak_this.strong_ref();
                if (!self)
                    return;
                JsonObject message;
                message.set("reason"sv, pause_reason_name(pause.reason));
                if (pause.reason_message.has_value())
                    message.set("message"sv, pause.reason_message->to_utf8());
                if (pause.exception.has_value())
                    message.set("exception"sv, serialize_value(*pause.exception));
                JsonArray frames;
                for (auto const& frame : pause.frames) {
                    JsonObject object;
                    object.set("id"sv, frame.id);
                    object.set("name"sv, frame.display_name.to_utf8());
                    object.set("source"sv, serialize_source(frame.location.source));
                    object.set("line"sv, frame.location.line);
                    object.set("column"sv, frame.location.column);
                    frames.must_append(move(object));
                }
                message.set("frames"sv, move(frames));
                self->async_send_message("paused"sv, move(message));
            },
            [weak_this = make_weak_ptr<DevToolsUI>()] {
                if (auto self = weak_this.strong_ref())
                    self->async_send_message("resumed"sv, JsonValue {});
            });
    } else if (action == "configure"sv) {
        DebuggerConfiguration configuration;
        configuration.pause_on_exceptions = request.get_bool("pauseOnExceptions"sv).value_or(false);
        configuration.ignore_caught_exceptions = !request.get_bool("pauseOnCaught"sv).value_or(false);
        configuration.skip_breakpoints = request.get_bool("skipBreakpoints"sv).value_or(false);
        delegate().configure_debugger(description, configuration);
    } else if (action == "pause"sv) {
        delegate().interrupt_debugger(description);
    } else if (action == "resume"sv || action == "stepOver"sv || action == "stepInto"sv || action == "stepOut"sv) {
        auto mode = action == "stepOver"sv ? DebuggerResumeMode::StepOver
            : action == "stepInto"sv       ? DebuggerResumeMode::StepInto
            : action == "stepOut"sv        ? DebuggerResumeMode::StepOut
                                           : DebuggerResumeMode::Continue;
        delegate().resume_debugger(description, mode);
    } else if (action == "setBreakpoint"sv) {
        auto location = breakpoint_location_of(request);
        if (!location.has_value())
            return;
        DebuggerBreakpointOptions options;
        if (auto condition = request.get_string("condition"sv); condition.has_value() && !condition->is_empty())
            options.condition = Utf16String::from_utf8(*condition);
        if (auto log = request.get_string("log"sv); log.has_value() && !log->is_empty())
            options.log_value = Utf16String::from_utf8(*log);
        delegate().set_debugger_breakpoint(description, location.release_value(), move(options), move(reply_done));
    } else if (action == "removeBreakpoint"sv) {
        auto location = breakpoint_location_of(request);
        if (location.has_value())
            delegate().remove_debugger_breakpoint(description, location.release_value(), move(reply_done));
    } else if (action == "scopes"sv) {
        auto frame_id = request.get_integer<u64>("frame"sv);
        if (!frame_id.has_value())
            return;
        delegate().retrieve_debugger_environments(description, *frame_id, [weak_this = make_weak_ptr<DevToolsUI>(), frame = *frame_id](auto result) {
            auto self = weak_this.strong_ref();
            if (!self)
                return;
            JsonObject reply;
            reply.set("frame"sv, frame);
            JsonArray environments;
            if (!result.is_error()) {
                for (auto const& environment : result.value()) {
                    JsonObject object;
                    object.set("type"sv, environment_type_name(environment.type));
                    if (environment.function_name.has_value())
                        object.set("function"sv, environment.function_name->to_utf8());
                    if (environment.object.has_value())
                        object.set("object"sv, serialize_value(*environment.object));
                    JsonArray bindings;
                    for (auto const& binding : environment.bindings) {
                        JsonObject entry;
                        entry.set("name"sv, binding.name.to_utf8());
                        entry.set("value"sv, serialize_value(binding.value));
                        bindings.must_append(move(entry));
                    }
                    object.set("bindings"sv, move(bindings));
                    environments.must_append(move(object));
                }
            }
            reply.set("environments"sv, move(environments));
            self->async_send_message("scopes"sv, move(reply));
        });
    } else if (action == "evaluate"sv) {
        auto frame_id = request.get_integer<u64>("frame"sv);
        if (!frame_id.has_value())
            return;
        delegate().evaluate_javascript_in_debugger_frame(description, *frame_id, request.get_string("code"sv).value_or({}), [weak_this = make_weak_ptr<DevToolsUI>()](auto result) {
            auto self = weak_this.strong_ref();
            if (!self)
                return;
            JsonObject reply;
            if (result.is_error()) {
                reply.set("error"sv, result.error());
            } else {
                reply.set("value"sv, serialize_value(result.value().value));
                reply.set("threw"sv, result.value().is_throw);
            }
            self->async_send_message("frameEvaluated"sv, move(reply));
        });
    }
}

void DevToolsUI::load_accessibility()
{
    if (!m_tab_id.has_value())
        return;
    delegate().inspect_accessibility_tree(tab_description(*m_tab_id), [weak_this = make_weak_ptr<DevToolsUI>()](ErrorOr<JsonValue> tree) {
        auto self = weak_this.strong_ref();
        if (!self)
            return;
        if (tree.is_error())
            self->async_send_message("accessibilityFailed"sv, MUST(String::formatted("{}", tree.error())));
        else
            self->async_send_message("accessibilityTree"sv, tree.release_value());
    });
}

static StringView style_sheet_type_name(Web::CSS::StyleSheetIdentifier::Type type)
{
    switch (type) {
    case Web::CSS::StyleSheetIdentifier::Type::StyleElement:
        return "style"sv;
    case Web::CSS::StyleSheetIdentifier::Type::LinkElement:
        return "link"sv;
    case Web::CSS::StyleSheetIdentifier::Type::ImportRule:
        return "import"sv;
    case Web::CSS::StyleSheetIdentifier::Type::UserAgent:
        return "browser"sv;
    case Web::CSS::StyleSheetIdentifier::Type::UserStyle:
        return "user"sv;
    }
    return "style"sv;
}

// The page's style sheets, by their index here, which the panel asks a sheet's text with.
void DevToolsUI::load_style_sheets()
{
    if (!m_tab_id.has_value())
        return;
    auto description = tab_description(*m_tab_id);
    delegate().listen_for_style_sheet_sources(description, [weak_this = make_weak_ptr<DevToolsUI>()](Web::CSS::StyleSheetIdentifier const& identifier, Utf16String text) {
        auto self = weak_this.strong_ref();
        if (!self)
            return;
        auto index = self->m_style_sheets.find_first_index_if([&](auto const& sheet) {
            return sheet.type == identifier.type && sheet.dom_element_unique_id == identifier.dom_element_unique_id && sheet.url == identifier.url;
        });
        if (!index.has_value())
            return;
        JsonObject reply;
        reply.set("index"sv, *index);
        reply.set("text"sv, text.to_utf8());
        self->async_send_message("styleSheet"sv, move(reply));
    });
    delegate().retrieve_style_sheets(description, [weak_this = make_weak_ptr<DevToolsUI>()](auto result) {
        auto self = weak_this.strong_ref();
        if (!self)
            return;
        JsonArray sheets;
        if (!result.is_error()) {
            self->m_style_sheets = result.release_value();
            for (size_t i = 0; i < self->m_style_sheets.size(); ++i) {
                auto const& sheet = self->m_style_sheets[i];
                // The browser's own sheets aren't the page's.
                if (sheet.type == Web::CSS::StyleSheetIdentifier::Type::UserAgent)
                    continue;
                JsonObject object;
                object.set("index"sv, i);
                object.set("type"sv, style_sheet_type_name(sheet.type));
                if (sheet.url.has_value())
                    object.set("url"sv, sheet.url->to_utf8());
                object.set("rules"sv, sheet.rule_count);
                sheets.must_append(move(object));
            }
        }
        self->async_send_message("styleSheets"sv, move(sheets));
    });
}

// {key, text, css}: the text laid out to read (pretty_print.rs), back as "prettyPrinted" with the key.
void DevToolsUI::pretty_print(JsonValue const& data)
{
    if (!data.is_object())
        return;
    auto const& request = data.as_object();
    auto text = request.get_string("text"sv).value_or({});
    String result;
    FFI::webview_pretty_print({ text.bytes().data(), text.bytes().size() }, request.get_bool("css"sv).value_or(false), &result, [](void* context, FFI::FfiBytes bytes) {
        *static_cast<String*>(context) = MUST(String::from_utf8(StringView { bytes.data, bytes.length }));
    });
    JsonObject reply;
    reply.set("key"sv, request.get_string("key"sv).value_or({}));
    reply.set("text"sv, move(result));
    async_send_message("prettyPrinted"sv, move(reply));
}

}
