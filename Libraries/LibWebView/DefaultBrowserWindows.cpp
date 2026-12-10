/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Optional.h>
#include <AK/Windows.h>
#include <LibWebView/DefaultBrowserWindows.h>

#include <shellapi.h>
#include <shobjidl.h>

namespace WebView {

// The names that the installer registers the browser under.
static constexpr wchar_t const* browser_key = L"Software\\Clients\\StartMenuInternet\\RoquBrowser\\shell\\open\\command";
static constexpr wchar_t const* url_prog_id = L"RoquBrowserURL";
static constexpr wchar_t const* registered_name = L"Roqu%20Browser";

enum class RegisteredFor : u8 {
    User,
    Machine,
};

static bool command_opens_this_browser(HKEY root)
{
    wchar_t command[MAX_PATH * 2] {};
    DWORD size = sizeof(command);
    if (RegGetValueW(root, browser_key, nullptr, RRF_RT_REG_SZ, nullptr, command, &size) != ERROR_SUCCESS)
        return false;

    wchar_t executable[MAX_PATH] {};
    if (GetModuleFileNameW(nullptr, executable, MAX_PATH) == 0)
        return false;

    // The command is the executable's path in quotes.
    wchar_t expected[MAX_PATH + 2] {};
    wsprintfW(expected, L"\"%s\"", executable);
    return lstrcmpiW(command, expected) == 0;
}

// Only the installed browser is registered, so one run from elsewhere, such as the build, cannot be the default.
static Optional<RegisteredFor> registration_of_this_browser()
{
    if (command_opens_this_browser(HKEY_CURRENT_USER))
        return RegisteredFor::User;
    if (command_opens_this_browser(HKEY_LOCAL_MACHINE))
        return RegisteredFor::Machine;
    return {};
}

static bool opens_urls_with_scheme(IApplicationAssociationRegistration& registration, wchar_t const* scheme)
{
    LPWSTR prog_id = nullptr;
    if (FAILED(registration.QueryCurrentDefault(scheme, AT_URLPROTOCOL, AL_EFFECTIVE, &prog_id)) || !prog_id)
        return false;
    auto is_ours = lstrcmpiW(prog_id, url_prog_id) == 0;
    CoTaskMemFree(prog_id);
    return is_ours;
}

void DefaultBrowserWindows::refresh()
{
    if (!registration_of_this_browser().has_value()) {
        did_read_status(DefaultBrowserStatus::Unavailable);
        return;
    }

    // Qt has COM set up on the main thread already; this only makes sure of it.
    auto initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IApplicationAssociationRegistration* registration = nullptr;
    auto created = CoCreateInstance(CLSID_ApplicationAssociationRegistration, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&registration));
    auto status = DefaultBrowserStatus::Unavailable;
    if (SUCCEEDED(created) && registration) {
        auto is_default = opens_urls_with_scheme(*registration, L"http") && opens_urls_with_scheme(*registration, L"https");
        status = is_default ? DefaultBrowserStatus::Default : DefaultBrowserStatus::NotDefault;
        registration->Release();
    }
    if (SUCCEEDED(initialized))
        CoUninitialize();
    did_read_status(status);
}

void DefaultBrowserWindows::make_default(Function<void(MakeDefaultBrowserResult const&)> on_complete)
{
    auto registration = registration_of_this_browser();
    if (!registration.has_value()) {
        on_complete({ .failed = true, .system_message = "Install Roqu Browser to make it the default."_string });
        return;
    }

    // The browser's page of the default apps, where the user picks it for links and files. The browser comes back to
    // the front afterwards and reads the status again then.
    wchar_t uri[128] {};
    wsprintfW(uri, L"ms-settings:defaultapps?%s=%s",
        registration == RegisteredFor::User ? L"registeredAppUser" : L"registeredAppMachine", registered_name);
    auto result = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", uri, nullptr, nullptr, SW_SHOWNORMAL));
    if (result <= 32) {
        on_complete({ .failed = true, .system_message = {} });
        return;
    }
    on_complete({});
}

}
