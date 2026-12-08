/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <LibDevTools/Actors/TabActor.h>
#include <LibWebCommon/WebView/ConsoleOutput.h>
#include <LibWebCommon/WebView/Debugger.h>
#include <LibWebView/Application.h>
#include <LibWebView/ViewImplementation.h>
#include <LibWebView/WebUI/DevToolsUI.h>

namespace WebView {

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
}

// NB: The browser implements these for the DevTools server, privately; they're public on the interface.
static DevTools::DevToolsDelegate const& delegate()
{
    return Application::the();
}

static DevTools::TabDescription tab_description(u64 tab_id)
{
    return { .id = tab_id, .title = {}, .url = {} };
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

    auto view = ViewImplementation::find_view_by_id(*tab_id);
    JsonObject tab;
    tab.set("url"sv, view->url().to_string());
    async_send_message("attached"sv, move(tab));
}

void DevToolsUI::detach()
{
    auto tab_id = exchange(m_tab_id, {});
    if (!tab_id.has_value() || !ViewImplementation::find_view_by_id(*tab_id).has_value())
        return;
    auto description = tab_description(*tab_id);
    delegate().stop_listening_for_console_messages(description);
    delegate().did_disconnect_devtools_client(description);
}

void DevToolsUI::evaluate(JsonValue const& data)
{
    if (!m_tab_id.has_value() || !data.is_string())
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

}
