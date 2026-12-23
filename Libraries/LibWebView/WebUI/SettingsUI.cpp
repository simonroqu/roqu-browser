/*
 * Copyright (c) 2025-2026, Tim Flynn <trflynn89@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/Platform.h>
#include <AK/QuickSort.h>
#include <AK/Utf16String.h>
#include <LibCore/BrowserVersion.h>
#include <LibCore/EventLoop.h>
#include <LibCore/GeolocationProvider.h>
#include <LibCore/Promise.h>
#include <LibRequests/RequestControlClient.h>
#include <LibCore/StandardPaths.h>
#include <LibThreading/Thread.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/HTML/AutoplayPolicy.h>
#include <LibWebView/Application.h>
#include <LibWebView/AuthenticatorManager.h>
#include <LibWebView/BrowsingSession.h>
#include <LibWebView/CrashReport.h>
#include <LibWebView/CrashReportStore.h>
#include <LibWebView/DefaultBrowser.h>
#include <LibWebView/PermissionManager.h>
#include <LibWebView/RequestServerManager.h>
#include <LibWebView/SavedLogins.h>
#include <LibWebView/SearchEngine.h>
#include <LibWebView/Spelling.h>
#include <LibWebView/WebCompatReport.h>
#include <LibWebView/WebContentClient.h>
#include <LibWebView/WebUI/SettingsUI.h>

namespace WebView {

static StringView config_variable_type_to_string(JsonValue::Type type)
{
    switch (type) {
    case JsonValue::Type::Null:
        return "null"sv;
    case JsonValue::Type::Bool:
        return "boolean"sv;
    case JsonValue::Type::Number:
        return "number"sv;
    case JsonValue::Type::String:
        return "string"sv;
    case JsonValue::Type::Array:
        return "array"sv;
    case JsonValue::Type::Object:
        return "object"sv;
    }

    VERIFY_NOT_REACHED();
}

static bool should_show_config_variable(ConfigVariableID id)
{
    // NB: The Debug menu has the toggle for this one.
    if (id == ConfigVariableID::ShowTabPerformanceMonitor)
        return false;
    // personal: Roqu has no feedback button.
    if (id == ConfigVariableID::ShowFeedbackButton)
        return false;
    if (id == ConfigVariableID::UseClientSideWindowDecorations)
        return Application::the().supports_client_side_window_decorations();
    if (id == ConfigVariableID::VerticalTabsHoverExpandDelay || id == ConfigVariableID::VerticalTabsHoverExpandAnimationDuration)
        return Application::the().supports_vertical_tabs();
    return true;
}

SettingsUISitePermissionsObserver::SettingsUISitePermissionsObserver(SettingsUI& settings_ui)
    : m_settings_ui(settings_ui)
    , m_manager(*Application::default_session().permission_manager)
{
    m_manager->register_observer(*this);
}

// The settings page can outlive the browsing session at shutdown.
SettingsUISitePermissionsObserver::~SettingsUISitePermissionsObserver()
{
    if (auto* manager = m_manager.ptr())
        manager->unregister_observer(*this);
}

void SettingsUISitePermissionsObserver::permissions_changed(PermissionManager const&)
{
    m_settings_ui.broadcast_settings_change();
}

void SettingsUI::register_interfaces()
{
    m_site_permissions_observer = make<SettingsUISitePermissionsObserver>(*this);

    register_interface("loadFeatures"sv, [this](auto const&) {
        load_features();
    });
    register_interface("loadCurrentSettings"sv, [this](auto const&) {
        load_current_settings();
    });
    register_interface("refreshSettings"sv, [this](auto const&) {
        broadcast_settings_change();
    });
    register_interface("loadAvailableEngines"sv, [this](auto const&) {
        load_available_engines();
    });

    register_interface("setTabSettings"sv, [this](auto const& data) {
        set_tab_settings(data);
    });
    register_interface("setSearchEngineSettings"sv, [this](auto const& data) {
        set_search_engine_settings(data);
    });
    register_interface("setContentBlockerEnabled"sv, [this](auto const& data) {
        set_content_blocker_enabled(data);
    });
    register_interface("setContentBlockerEnabledForSite"sv, [this](auto const& data) {
        set_content_blocker_enabled_for_site(data);
    });
    register_interface("setContentBlockerListEnabled"sv, [this](auto const& data) {
        set_content_blocker_list_enabled(data);
    });
    register_interface("setUserScriptEnabled"sv, [this](auto const& data) {
        set_user_script_enabled(data);
    });
    register_interface("setResponseRewritesEnabled"sv, [this](auto const& data) {
        set_response_rewrites_enabled(data);
    });
    register_interface("setCookieBanners"sv, [this](auto const& data) {
        set_cookie_banners(data);
    });
    register_interface("loadSavedLogins"sv, [this](auto const&) {
        load_saved_logins();
    });
    register_interface("requestSavedLoginPassword"sv, [this](auto const& data) {
        request_saved_login_password(data);
    });
    register_interface("unlockSavedLogins"sv, [this](auto const& data) {
        unlock_saved_logins(data);
    });
    register_interface("updateSavedLogin"sv, [this](auto const& data) {
        update_saved_login(data);
    });
    register_interface("deleteSavedLogin"sv, [this](auto const& data) {
        delete_saved_login(data);
    });
    register_interface("loadSpelling"sv, [this](auto const&) {
        send_spelling_state();
    });
    register_interface("setSpellChecking"sv, [this](auto const& data) {
        if (data.is_bool())
            Application::settings().set_spell_checking_enabled(data.as_bool());
        send_spelling_state();
    });
    register_interface("setSpellingLanguages"sv, [this](auto const& data) {
        set_spelling_languages(data);
    });
    register_interface("downloadDictionary"sv, [this](auto const& data) {
        download_dictionary(data);
    });
    register_interface("removeDictionary"sv, [this](auto const& data) {
        remove_dictionary(data);
    });
    register_interface("addSavedLogin"sv, [this](auto const& data) {
        add_saved_login(data);
    });
    register_interface("exportSavedLogins"sv, [this](auto const&) {
        export_saved_logins();
    });
    register_interface("setYouTubeOption"sv, [this](auto const& data) {
        set_youtube_option(data);
    });
    register_interface("setUboScriptletsEnabled"sv, [this](auto const& data) {
        set_ubo_scriptlets_enabled(data);
    });
    register_interface("setFilterListUpdatesEnabled"sv, [this](auto const& data) {
        set_filter_list_updates_enabled(data);
    });
#if defined(LADYBIRD_HAS_UPDATE_CHECK)
    register_interface("setUpdateChecksEnabled"sv, [this](auto const& data) {
        set_update_checks_enabled(data);
    });
#endif
    register_interface("setAppearance"sv, [this](auto const& data) {
        set_appearance(data);
    });
    register_interface("makeDefaultBrowser"sv, [this](auto const& data) {
        make_default_browser(data);
    });

    if (host() == "welcome"sv) {
        register_interface("completeFirstRun"sv, [this](auto const& data) {
            complete_first_run(data);
        });
        return;
    }

    register_interface("loadCrashReportsWaiting"sv, [this](auto const&) {
        crash_reports_changed();
    });
    // personal: Opens a new issue in Roqu's repository, with this build's details filled in.
    register_interface("reportProblem"sv, [](auto const&) {
        Application::the().open_url_in_new_tab(new_bug_report_url({ .disable_sandbox = Application::browser_options().disable_sandbox }), Web::HTML::ActivateTab::Yes);
    });

    register_interface("showCrashReports"sv, [this](auto const&) {
        if (!CrashReport::is_supported()) {
            async_send_message("crashReportsStatus"sv, "Crash reporting is not available on this platform yet."_string);
            return;
        }
        auto result = CrashReportStore::the().show_directory();
        async_send_message("crashReportsStatus"sv, result.is_error() ? "Could not open the crash reports folder."_string : String {});
    });

    register_interface("setNewTabPageURL"sv, [this](auto const& data) {
        set_new_tab_page_url(data);
    });
    register_interface("setRestorePreviousSession"sv, [this](auto const& data) {
        set_restore_previous_session(data);
    });
    register_interface("setLanguages"sv, [this](auto const& data) {
        set_languages(data);
    });
    register_interface("setOffersTranslation"sv, [this](auto const& data) {
        set_offers_translation(data);
    });
    register_interface("setTranslationLanguage"sv, [this](auto const& data) {
        set_translation_language(data);
    });
    register_interface("resetHostSetting"sv, [this](auto const& data) {
        reset_host_setting(data);
    });
    register_interface("setContentSettings"sv, [this](auto const& data) {
        set_content_settings(data);
    });
    register_interface("setBrowsingBehavior"sv, [this](auto const& data) {
        set_browsing_behavior(data);
    });
    register_interface("setConfigVariable"sv, [this](auto const& data) {
        set_config_variable(data);
    });

    register_interface("addCustomSearchEngine"sv, [this](auto const& data) {
        add_custom_search_engine(data);
    });
    register_interface("removeCustomSearchEngine"sv, [this](auto const& data) {
        remove_custom_search_engine(data);
    });

    register_interface("loadForciblyEnabledSiteSettings"sv, [this](auto const&) {
        load_forcibly_enabled_site_settings();
    });
    register_interface("setSiteSettingPolicy"sv, [this](auto const& data) {
        set_site_setting_policy(data);
    });
    register_interface("addSiteSettingFilter"sv, [this](auto const& data) {
        add_site_setting_filter(data);
    });
    register_interface("removeSiteSettingFilter"sv, [this](auto const& data) {
        remove_site_setting_filter(data);
    });
    register_interface("removeAllSiteSettingFilters"sv, [this](auto const& data) {
        remove_all_site_setting_filters(data);
    });

    register_interface("estimateBrowsingDataSizes"sv, [this](auto const& data) {
        estimate_browsing_data_sizes(data);
    });
    register_interface("clearBrowsingData"sv, [this](auto const& data) {
        clear_browsing_data(data);
    });
    register_interface("loadPasskeys"sv, [this](auto const&) {
        load_passkeys();
    });
    register_interface("removePasskey"sv, [this](auto const& data) {
        remove_passkey(data);
    });
    register_interface("setGlobalPrivacyControl"sv, [this](auto const& data) {
        set_global_privacy_control(data);
    });
    register_interface("setCrashReportSending"sv, [this](auto const& data) {
        set_crash_report_sending(data);
    });

    register_interface("setServicesNetworkAccessEnabled"sv, [this](auto const& data) {
        set_services_network_access_enabled(data);
    });
    register_interface("updateContentBlockerLists"sv, [this](auto const& data) {
        update_content_blocker_lists(data);
    });
    register_interface("addCustomContentBlockerSubscription"sv, [this](auto const& data) {
        add_custom_content_blocker_subscription(data);
    });
    register_interface("removeContentBlockerList"sv, [this](auto const& data) {
        remove_content_blocker_list(data);
    });
    register_interface("importLocalContentBlockerList"sv, [this](auto const& data) {
        import_local_content_blocker_list(data);
    });
    register_interface("setCustomContentBlockerFilters"sv, [this](auto const& data) {
        set_custom_content_blocker_filters(data);
    });

    register_interface("setDNSSettings"sv, [this](auto const& data) {
        set_dns_settings(data);
    });
    register_interface("setDNSExceptions"sv, [](auto const& data) {
        Application::settings().set_dns_exceptions(Settings::parse_dns_exceptions(data));
    });
    register_interface("detectDNSServer"sv, [this](auto const& data) {
        detect_dns_server(data);
    });
}

void SettingsUI::load_features()
{
    auto& application = Application::the();

    JsonObject features;
    features.set("menuBar"_string, application.supports_system_menu_bar());
    features.set("primaryPaste"_string, application.supports_clipboard_type(Application::ClipboardType::Selection));
    features.set("verticalTabs"_string, application.supports_vertical_tabs());
    features.set("geolocation"_string, Core::GeolocationProvider::is_available());

    async_send_message("loadFeatures"sv, move(features));
}

JsonObject SettingsUI::serialize_settings() const
{
    auto settings_json = Application::settings().serialize_json();
    auto settings = move(settings_json.as_object());

    settings.set("defaultNewTabPageURL"sv, Settings::default_new_tab_page_url().serialize());
    settings.set("saveFailed"sv, Application::settings().last_save_failed());

    // personal: Roqu's own blocking scripts, each with its switch.
    JsonArray user_scripts;
    for (auto const& script : Application::user_script_files()) {
        JsonObject entry;
        entry.set("fileName"sv, script.file_name);
        entry.set("name"sv, script.name);
        entry.set("enabled"sv, Application::settings().user_script_enabled(script.file_name));
        user_scripts.must_append(move(entry));
    }
    settings.set("userScripts"sv, move(user_scripts));

    switch (Application::the().default_browser().status()) {
    case DefaultBrowserStatus::Unknown:
        break;
    case DefaultBrowserStatus::Unavailable:
        settings.set("defaultBrowser"sv, "unavailable"_string);
        break;
    case DefaultBrowserStatus::NotDefault:
        settings.set("defaultBrowser"sv, "not-default"_string);
        break;
    case DefaultBrowserStatus::Default:
        settings.set("defaultBrowser"sv, "default"_string);
        break;
    }

    // The sites the user allowed or blocked, for each permission.
    JsonObject site_settings;
    site_settings.set("autoplay"sv, settings.get("autoplay"sv).value());
    for (auto name : Web::Permissions::PERMISSION_NAMES) {
        JsonArray sites;
        for (auto const& site : Application::default_session().permission_manager->site_decisions(name)) {
            JsonObject entry;
            entry.set("filter"sv, site.origin.serialize());
            switch (site.decision) {
            case PermissionDecision::Allow:
                entry.set("policy"sv, "allow"_string);
                break;
            case PermissionDecision::AllowOnce:
                entry.set("policy"sv, "allow-once"_string);
                break;
            case PermissionDecision::Block:
                entry.set("policy"sv, "block"_string);
                break;
            }
            sites.must_append(move(entry));
        }

        JsonObject setting;
        setting.set("policy"sv, Application::settings().permission_policy(name) == PermissionPolicy::Block ? "block"sv : "ask"sv);
        setting.set("siteFilters"sv, move(sites));
        site_settings.set(Web::Permissions::to_string(name), move(setting));
    }

    settings.set("siteSettings"sv, move(site_settings));

    JsonArray config_variables;
    for (auto const& variable : config_variable_definitions()) {
        if (!should_show_config_variable(variable.id))
            continue;

        JsonObject variable_object;
        variable_object.set("name"sv, variable.name);
        variable_object.set("title"sv, variable.title);
        variable_object.set("description"sv, variable.description);
        variable_object.set("type"sv, config_variable_type_to_string(variable.default_value.type()));
        if (variable.array_element_type.has_value())
            variable_object.set("elementType"sv, config_variable_type_to_string(*variable.array_element_type));
        if (variable.depends_on.has_value())
            variable_object.set("dependsOn"sv, config_variable_definition(*variable.depends_on).name);
        variable_object.set("defaultValue"sv, variable.default_value);
        variable_object.set("value"sv, Application::settings().config_variable(variable.id));

        config_variables.must_append(move(variable_object));
    }

    settings.set("configVariableDefinitions"sv, move(config_variables));

    JsonArray lists;
    for (auto const& list : Application::settings().content_blocker_lists()) {
        JsonObject object;
        object.set("identifier"sv, list.identifier);
        object.set("name"sv, list.name);
        object.set("description"sv, list.description);
        object.set("url"sv, list.url.has_value() ? JsonValue(list.url->serialize()) : JsonValue {});
        object.set("builtIn"sv, list.built_in);
        object.set("languageSpecific"sv, list.language_specific);
        object.set("enabled"sv, list.enabled);
        auto updated = Application::the().content_blocker_list_last_updated_at(list.identifier);
        object.set("lastUpdatedAt"sv, updated.has_value() ? JsonValue(updated->milliseconds_since_epoch()) : JsonValue {});
        lists.must_append(move(object));
    }
    settings.set("contentBlockerLists"sv, move(lists));
    settings.set("contentBlockerListUpdateInProgress"sv, Application::the().content_blocker_list_update_in_progress());

    return settings;
}

void SettingsUI::load_current_settings()
{
    m_current_settings = serialize_settings();
    async_send_message("loadSettings"sv, *m_current_settings);
}

void SettingsUI::broadcast_settings_change()
{
    if (!m_current_settings.has_value() || m_settings_change_scheduled)
        return;
    m_settings_change_scheduled = true;

    // Defer to allow the current handler to finish, including any downloads started after changing a setting.
    Core::deferred_invoke([weak_this = make_weak_ptr<SettingsUI>()] {
        auto* self = weak_this.ptr();
        if (!self)
            return;

        auto settings = self->serialize_settings();
        JsonObject changes;

        settings.for_each_member([&](auto const& name, auto const& value) {
            auto previous = self->m_current_settings->get(name);
            if (!previous.has_value() || !previous->equals(value))
                changes.set(name, value);
        });

        self->m_current_settings->for_each_member([&](auto const& name, auto const&) {
            if (!settings.has(name))
                changes.set(name, JsonValue {});
        });
        self->m_current_settings = move(settings);
        self->m_settings_change_scheduled = false;

        if (!changes.is_empty())
            self->async_send_message("loadSettings"sv, changes);
    });
}

void SettingsUI::complete_first_run(JsonValue const&)
{
    auto& settings = Application::settings();

    if (auto result = settings.complete_first_run(); result.is_error()) {
        async_send_message("firstRunError"sv, "Could not save your settings. Please try again."_string);
        return;
    }

    async_send_message("firstRunCompleted"sv, settings.new_tab_page_url().serialize());
}

void SettingsUI::make_default_browser(JsonValue const&)
{
    Application::the().default_browser().make_default([weak_this = make_weak_ptr<SettingsUI>()](MakeDefaultBrowserResult const& result) {
        auto self = weak_this.strong_ref();
        if (!self)
            return;

        if (!result.failed) {
            self->async_send_message("defaultBrowserResult"sv, JsonValue {});
            return;
        }

        auto failure = result.system_message.has_value()
            ? MUST(String::formatted("Could not make Roqu Browser the default browser. The system reported: {}", *result.system_message))
            : "Could not make Roqu Browser the default browser. Choose it in your system settings instead."_string;
        self->async_send_message("defaultBrowserResult"sv, move(failure));
    });
}

void SettingsUI::set_new_tab_page_url(JsonValue const& new_tab_page_url)
{
    if (!new_tab_page_url.is_string())
        return;

    auto parsed_new_tab_page_url = URL::Parser::basic_parse(new_tab_page_url.as_string());
    if (!parsed_new_tab_page_url.has_value())
        return;

    Application::settings().set_new_tab_page_url(parsed_new_tab_page_url.release_value());
}

void SettingsUI::set_restore_previous_session(JsonValue const& restore_previous_session)
{
    if (!restore_previous_session.is_bool())
        return;

    Application::settings().set_restore_previous_session(restore_previous_session.as_bool());
}

void SettingsUI::set_languages(JsonValue const& languages)
{
    auto parsed_languages = Settings::parse_json_languages(languages);
    Application::settings().set_languages(move(parsed_languages));
}

void SettingsUI::set_offers_translation(JsonValue const& offers_translation)
{
    if (offers_translation.is_bool())
        Application::settings().set_offers_translation(offers_translation.as_bool());
}

void SettingsUI::set_translation_language(JsonValue const& language)
{
    // Only a language tag, or nothing for the website languages.
    if (!language.is_string() || language.as_string().bytes().size() > 16 || !all_of(language.as_string().bytes_as_string_view(), [](auto c) { return is_ascii_alphanumeric(c) || c == '-'; }))
        return;
    Application::settings().set_translation_language(language.as_string().is_empty() ? Optional<String> {} : language.as_string());
}

void SettingsUI::set_appearance(JsonValue const& appearance)
{
    auto parsed_appearance = Settings::parse_appearance(appearance);
    Application::settings().set_appearance(parsed_appearance);
}

void SettingsUI::set_content_settings(JsonValue const& content_settings)
{
    auto& settings = Application::settings();
    auto parsed_content_settings = Settings::parse_content_settings(content_settings);
    auto const& current_content_settings = settings.content_settings();

    // Host choices change through their own controls, independently of edits to the default.
    parsed_content_settings.zoom_per_host = current_content_settings.zoom_per_host;
    parsed_content_settings.force_dark_per_host = current_content_settings.force_dark_per_host;

    Application::settings().set_content_settings(move(parsed_content_settings));
}

void SettingsUI::reset_host_setting(JsonValue const& data)
{
    if (!data.is_object())
        return;

    auto setting = data.as_object().get_string("setting"sv);
    auto host = data.as_object().get_string("host"sv);
    if (data.as_object().has("host"sv) && !host.has_value())
        return;

    auto host_view = host.map([](auto const& value) { return value.bytes_as_string_view(); });

    if (setting == "zoom"sv)
        Application::settings().reset_host_setting(HostSetting::Zoom, host_view);
    else if (setting == "force-dark"sv)
        Application::settings().reset_host_setting(HostSetting::ForceDark, host_view);
}

void SettingsUI::set_tab_settings(JsonValue const& tab_settings)
{
    auto& settings = Application::settings();
    auto parsed_tab_settings = Settings::parse_tab_settings(tab_settings);
    auto const& current_tab_settings = settings.tab_settings();

    // Collapsed/expanded vertical tabs and their width are not controlled by the settings UI. Don't overwrite them.
    parsed_tab_settings.vertical_tabs_expanded = current_tab_settings.vertical_tabs_expanded;
    parsed_tab_settings.vertical_tabs_expanded_width = current_tab_settings.vertical_tabs_expanded_width;
    parsed_tab_settings.extension_side_panel_width = current_tab_settings.extension_side_panel_width;

    // NB: A sidebar layout picked on the welcome page opens expanded, so the choice shows in the window at once.
    if (host() == "welcome"sv && parsed_tab_settings.vertical_tabs_enabled)
        parsed_tab_settings.vertical_tabs_expanded = true;

    settings.set_tab_settings(parsed_tab_settings);
}

void SettingsUI::set_browsing_behavior(JsonValue const& browsing_behavior)
{
    auto parsed_browsing_behavior = Settings::parse_browsing_behavior(browsing_behavior);
    Application::settings().set_browsing_behavior(parsed_browsing_behavior);
}

void SettingsUI::set_config_variable(JsonValue const& variable)
{
    if (!variable.is_object())
        return;

    auto name = variable.as_object().get_string("name"sv);
    auto value = variable.as_object().get("value"sv);
    if (!name.has_value() || !value.has_value())
        return;

    Application::settings().set_config_variable(*name, *value);
}

void SettingsUI::load_available_engines()
{
    JsonArray search_engines;
    for (auto const& engine : WebView::builtin_search_engines()) {
        JsonObject object;
        object.set("name"sv, engine.name);
        object.set("supportsSuggestions"sv, engine.suggestions_url.has_value());
        search_engines.must_append(move(object));
    }

    JsonObject engines;
    engines.set("search"sv, move(search_engines));

    async_send_message("loadEngines"sv, move(engines));
}

void SettingsUI::set_search_engine_settings(JsonValue const& data)
{
    if (!data.is_object())
        return;

    auto engine = data.as_object().get("engine"sv);
    auto suggestions = data.as_object().get_bool("suggestions"sv);
    if (!engine.has_value() || (!engine->is_null() && !engine->is_string()) || !suggestions.has_value())
        return;

    auto& settings = Application::settings();
    SearchEngineSettings search_engine_settings;
    if (engine->is_string())
        search_engine_settings.engine = settings.find_search_engine_by_name(engine->as_string());
    search_engine_settings.suggestions = *suggestions;
    settings.set_search_engine_settings(move(search_engine_settings));
}

void SettingsUI::add_custom_search_engine(JsonValue const& search_engine)
{
    if (auto custom_engine = Settings::parse_custom_search_engine(search_engine); custom_engine.has_value())
        Application::settings().add_custom_search_engine(custom_engine.release_value());
}

void SettingsUI::remove_custom_search_engine(JsonValue const& search_engine)
{
    if (auto custom_engine = Settings::parse_custom_search_engine(search_engine); custom_engine.has_value())
        Application::settings().remove_custom_search_engine(*custom_engine);
}

void SettingsUI::load_forcibly_enabled_site_settings()
{
    JsonArray site_settings;

    if (Application::web_content_options().enable_autoplay == EnableAutoplay::Yes)
        site_settings.must_append("autoplay"sv);

    async_send_message("forciblyEnableSiteSettings"sv, move(site_settings));
}

void SettingsUI::set_site_setting_policy(JsonValue const& site_setting)
{
    if (!site_setting.is_object())
        return;

    auto setting = site_setting.as_object().get_string("setting"sv);
    auto policy = site_setting.as_object().get_string("policy"sv);
    if (!setting.has_value() || !policy.has_value() || !policy->is_ascii())
        return;

    if (*setting == "autoplay"sv) {
        auto policy_utf16 = Utf16View::from_ascii(*policy);
        if (auto parsed = Web::HTML::autoplay_policy_from_string(policy_utf16); parsed.has_value())
            Application::settings().set_autoplay_policy(*parsed);
    } else if (auto name = Web::Permissions::permission_name_from_string(*setting); name.has_value()) {
        if (*policy == "ask"sv)
            Application::settings().set_permission_policy(*name, PermissionPolicy::Ask);
        else if (*policy == "block"sv)
            Application::settings().set_permission_policy(*name, PermissionPolicy::Block);
    }
}

static Optional<URL::Origin> site_setting_origin(String const& filter)
{
    auto url = URL::Parser::basic_parse(filter.bytes_as_string_view().trim_whitespace());
    if (!url.has_value() || url->origin().is_opaque())
        return {};
    return url->origin();
}

void SettingsUI::add_site_setting_filter(JsonValue const& site_setting)
{
    if (!site_setting.is_object())
        return;

    auto setting = site_setting.as_object().get_string("setting"sv);
    auto filter = site_setting.as_object().get_string("filter"sv);
    auto policy = site_setting.as_object().get_string("policy"sv);
    if (!setting.has_value() || !filter.has_value() || !policy.has_value() || !policy->is_ascii())
        return;

    auto origin = site_setting_origin(*filter);
    if (!origin.has_value())
        return;

    if (*setting == "autoplay"sv) {
        auto policy_utf16 = Utf16String::from_utf8_without_validation(*policy);
        if (auto parsed = Web::HTML::autoplay_policy_from_string(policy_utf16.utf16_view()); parsed.has_value())
            Application::settings().add_autoplay_site_filter(origin->serialize(), *parsed);
    } else if (auto name = Web::Permissions::permission_name_from_string(*setting); name.has_value()) {
        PermissionDecision decision;
        if (*policy == "allow"sv)
            decision = PermissionDecision::Allow;
        else if (*policy == "block"sv)
            decision = PermissionDecision::Block;
        else
            return;

        Application::default_session().permission_manager->set_decision(*name, *origin, decision);
    }
}

void SettingsUI::remove_site_setting_filter(JsonValue const& site_setting)
{
    if (!site_setting.is_object())
        return;

    auto setting = site_setting.as_object().get_string("setting"sv);
    auto filter = site_setting.as_object().get_string("filter"sv);
    if (!setting.has_value() || !filter.has_value())
        return;

    auto origin = site_setting_origin(*filter);
    if (!origin.has_value())
        return;

    if (*setting == "autoplay"sv) {
        Application::settings().remove_autoplay_site_filter(origin->serialize());
    } else if (auto name = Web::Permissions::permission_name_from_string(*setting); name.has_value()) {
        Application::default_session().permission_manager->set_decision(*name, *origin, {});
    }
}

void SettingsUI::remove_all_site_setting_filters(JsonValue const& site_setting)
{
    if (!site_setting.is_object())
        return;

    auto setting = site_setting.as_object().get_string("setting"sv);
    if (!setting.has_value())
        return;

    if (*setting == "autoplay"sv) {
        Application::settings().remove_all_autoplay_site_filters();
    } else if (auto name = Web::Permissions::permission_name_from_string(*setting); name.has_value()) {
        auto& manager = *Application::default_session().permission_manager;

        for (auto const& site : manager.site_decisions(*name))
            manager.set_decision(*name, site.origin, {});
    }
}

void SettingsUI::estimate_browsing_data_sizes(JsonValue const& options)
{
    if (!options.is_object())
        return;

    auto& application = Application::the();

    auto since = [&]() {
        if (auto since = options.as_object().get_integer<i64>("since"sv); since.has_value())
            return UnixDateTime::from_milliseconds_since_epoch(*since);
        return UnixDateTime::earliest();
    }();

    application.estimate_browsing_data_size_accessed_since(since)
        ->when_resolved([weak_this = make_weak_ptr<SettingsUI>()](Application::BrowsingDataSizes const& sizes) {
            JsonObject result;

            result.set("cacheSizeSinceRequestedTime"sv, sizes.cache_size_since_requested_time);
            result.set("totalCacheSize"sv, sizes.total_cache_size);

            result.set("siteDataSizeSinceRequestedTime"sv, sizes.site_data_size_since_requested_time);
            result.set("totalSiteDataSize"sv, sizes.total_site_data_size);

            if (auto self = weak_this.strong_ref())
                self->async_send_message("estimatedBrowsingDataSizes"sv, move(result));
        })
        .when_rejected([](Error const& error) {
            dbgln("Failed to estimate browsing data sizes: {}", error);
        });
}

void SettingsUI::clear_browsing_data(JsonValue const& options)
{
    if (!options.is_object())
        return;

    Application::ClearBrowsingDataOptions clear_browsing_data_options;

    if (auto since = options.as_object().get_integer<i64>("since"sv); since.has_value())
        clear_browsing_data_options.since = UnixDateTime::from_milliseconds_since_epoch(*since);

    clear_browsing_data_options.delete_cached_files = options.as_object().get_bool("cachedFiles"sv).value_or(false)
        ? Application::ClearBrowsingDataOptions::Delete::Yes
        : Application::ClearBrowsingDataOptions::Delete::No;

    clear_browsing_data_options.delete_history = options.as_object().get_bool("history"sv).value_or(false)
        ? Application::ClearBrowsingDataOptions::Delete::Yes
        : Application::ClearBrowsingDataOptions::Delete::No;

    clear_browsing_data_options.delete_download_history = options.as_object().get_bool("downloadHistory"sv).value_or(false)
        ? Application::ClearBrowsingDataOptions::Delete::Yes
        : Application::ClearBrowsingDataOptions::Delete::No;

    clear_browsing_data_options.delete_site_data = options.as_object().get_bool("siteData"sv).value_or(false)
        ? Application::ClearBrowsingDataOptions::Delete::Yes
        : Application::ClearBrowsingDataOptions::Delete::No;

    auto& application = Application::the();

    application.clear_browsing_data(clear_browsing_data_options)
        ->when_resolved([weak_this = make_weak_ptr<SettingsUI>()](Empty) {
            if (auto self = weak_this.strong_ref())
                self->async_send_message("clearedBrowsingData"sv, {});
        })
        .when_rejected([](Error const& error) {
            dbgln("Failed to clear browser data: {}", error);
        });
}

void SettingsUI::set_global_privacy_control(JsonValue const& global_privacy_control)
{
    if (!global_privacy_control.is_bool())
        return;

    Application::settings().set_global_privacy_control(global_privacy_control.as_bool() ? GlobalPrivacyControl::Yes : GlobalPrivacyControl::No);
}

void SettingsUI::load_passkeys()
{
    // NB: The user opened the settings to see the passkeys, so the platform can ask them to open what keeps them.
    AuthenticatorManager::the().open_platform_passkeys([weak_this = make_weak_ptr<SettingsUI>()] {
        if (auto self = weak_this.strong_ref())
            self->send_passkeys();
    });
}

void SettingsUI::platform_passkeys_did_change(Badge<AuthenticatorManager>)
{
    if (m_shows_passkeys)
        send_passkeys();
}

void SettingsUI::send_passkeys()
{
    auto& manager = AuthenticatorManager::the();
    JsonArray passkeys;
    // NB: A first read of the passkeys tells the pages that show them that they changed. This page gets them below.
    m_shows_passkeys = false;
    auto stored_passkeys = manager.platform_passkeys();
    m_shows_passkeys = true;
    for (auto const& passkey : stored_passkeys.has_value() ? stored_passkeys->span() : ReadonlySpan<AuthenticatorManager::StoredPasskey> {}) {
        JsonObject entry;
        entry.set("id"sv, passkey.id);
        entry.set("site"sv, passkey.rp_id);
        entry.set("account"sv, passkey.account.to_utf8());
        // NB: Milliseconds since the epoch, as a JS Date takes them.
        if (passkey.creation_time.has_value())
            entry.set("created"sv, passkey.creation_time->milliseconds_since_epoch());
        if (passkey.last_used_time.has_value())
            entry.set("lastUsed"sv, passkey.last_used_time->milliseconds_since_epoch());
        passkeys.must_append(move(entry));
    }
    JsonObject data;
    data.set("available"sv, manager.has_platform_passkeys());
    data.set("failed"sv, !stored_passkeys.has_value());
    data.set("passkeys"sv, move(passkeys));
    async_send_message("loadPasskeys"sv, move(data));
}

void SettingsUI::remove_passkey(JsonValue const& id)
{
    if (!id.is_string())
        return;
    // NB: The user asked to remove the passkey, so the platform can ask them to open what keeps it. The platform
    //     removes nothing while that is not open.
    AuthenticatorManager::the().open_platform_passkeys([weak_this = make_weak_ptr<SettingsUI>(), id = id.as_string()] {
        auto self = weak_this.strong_ref();
        if (!self)
            return;
        // NB: A removal that passes sends the passkeys to each page that shows them, and this is one.
        if (!AuthenticatorManager::the().remove_platform_passkey(id)) {
            self->async_send_message("passkeyRemovalFailed"sv, JsonValue {});
            self->send_passkeys();
        }
    });
}

void SettingsUI::crash_reports_changed()
{
    if (has_client())
        async_send_message("crashReportsWaiting"sv, CrashReportOutbox::the().waiting_report_count());
}

void SettingsUI::set_crash_report_sending(JsonValue const& crash_report_sending)
{
    if (!crash_report_sending.is_string())
        return;

    auto sending = crash_report_sending_from_string(crash_report_sending.as_string());
    Application::settings().set_crash_report_sending(sending);

    if (sending == CrashReportSending::NeverSend)
        CrashReportOutbox::the().discard_all();
}

void SettingsUI::set_services_network_access_enabled(JsonValue const& enabled)
{
    if (!enabled.is_bool())
        return;

    Application::settings().set_background_networking_enabled(enabled.as_bool());
}

void SettingsUI::set_filter_list_updates_enabled(JsonValue const& enabled)
{
    if (!enabled.is_bool())
        return;

    Application::settings().set_filter_list_updates_enabled(enabled.as_bool());
}

#if defined(LADYBIRD_HAS_UPDATE_CHECK)
void SettingsUI::set_update_checks_enabled(JsonValue const& enabled)
{
    if (!enabled.is_bool())
        return;

    Application::settings().set_update_checks_enabled(enabled.as_bool());
}
#endif

void SettingsUI::update_content_blocker_lists(JsonValue const&)
{
    Application::the().update_content_blocker_lists({});
    broadcast_settings_change();
}

void SettingsUI::set_content_blocker_enabled(JsonValue const& enabled)
{
    if (!enabled.is_bool())
        return;

    Application::settings().set_content_blocker_enabled(enabled.as_bool());

    if (enabled.as_bool()) {
        for (auto const& list : Application::settings().content_blocker_lists()) {
            if (list.enabled)
                Application::the().download_content_blocker_list_if_needed({}, list.identifier);
        }
    }
}

void SettingsUI::set_user_script_enabled(JsonValue const& value)
{
    if (!value.is_object())
        return;
    auto file_name = value.as_object().get_string("fileName"sv);
    auto enabled = value.as_object().get_bool("enabled"sv);
    if (!file_name.has_value() || !enabled.has_value())
        return;

    Application::settings().set_user_script_enabled(*file_name, *enabled);
    Application::the().user_script_settings_changed();
    broadcast_settings_change();
}

void SettingsUI::set_response_rewrites_enabled(JsonValue const& enabled)
{
    if (!enabled.is_bool())
        return;

    Application::settings().set_response_rewrites_enabled(enabled.as_bool());
    Application::request_server_manager().response_rewrites_changed();
    broadcast_settings_change();
}

void SettingsUI::set_ubo_scriptlets_enabled(JsonValue const& enabled)
{
    if (!enabled.is_bool())
        return;

    Application::settings().set_ubo_scriptlets_enabled(enabled.as_bool());
    broadcast_settings_change();
}

// How long the saved logins stay unlocked after the user entered their login password.
static constexpr auto SAVED_LOGINS_UNLOCK_DURATION = AK::Duration::from_seconds(300);

// The host of a saved login's origin, as the list shows it.
static String saved_login_host(SavedLogin const& login)
{
    auto url = URL::Parser::basic_parse(login.origin);
    if (!url.has_value() || !url->host().has_value())
        return login.origin;
    return MUST(String::from_utf8(url->serialized_host()));
}

static Optional<size_t> find_saved_login(Vector<SavedLogin> const& logins, JsonObject const& request)
{
    auto origin = request.get_string("origin"sv);
    auto username = request.get_string("username"sv);
    if (!origin.has_value() || !username.has_value())
        return {};
    return logins.find_first_index_if([&](auto const& login) { return login.origin == *origin && login.username == *username; });
}

void SettingsUI::load_saved_logins()
{
    JsonObject data;
    switch (saved_logins_unlock_method()) {
    case SavedLoginsUnlock::LoginPassword:
        data.set("unlockMethod"sv, "password"sv);
        break;
    case SavedLoginsUnlock::System:
        data.set("unlockMethod"sv, "system"sv);
        break;
    case SavedLoginsUnlock::Unavailable:
        data.set("unlockMethod"sv, "none"sv);
        break;
    }
    auto logins = read_saved_logins_from_keyring();
    if (logins.is_error()) {
        data.set("failed"sv, MUST(String::formatted("{}", logins.error())));
        async_send_message("loadSavedLogins"sv, move(data));
        return;
    }
    quick_sort(logins.value(), [](auto const& a, auto const& b) {
        auto a_host = saved_login_host(a);
        auto b_host = saved_login_host(b);
        return a_host != b_host ? a_host < b_host : a.username < b.username;
    });
    // NB: Without the passwords, which the page only gets one at a time, unlocked.
    JsonArray list;
    for (auto const& login : logins.value()) {
        JsonObject entry;
        entry.set("origin"sv, login.origin);
        entry.set("host"sv, saved_login_host(login));
        entry.set("username"sv, login.username);
        list.must_append(move(entry));
    }
    data.set("logins"sv, move(list));
    async_send_message("loadSavedLogins"sv, move(data));
}

bool SettingsUI::saved_logins_unlocked() const
{
    return MonotonicTime::now_coarse() < m_saved_logins_unlocked_until;
}

// Does what the page asked a password for: shows it ("show", "edit") or puts it on the clipboard ("copy"), where the
// page never sees it.
void SettingsUI::send_saved_login_password(JsonObject const& request)
{
    auto logins = read_saved_logins_from_keyring();
    auto index = logins.is_error() ? Optional<size_t> {} : find_saved_login(logins.value(), request);
    if (!index.has_value()) {
        async_send_message("savedLoginFailed"sv, "Roqu Browser could not read this password from the keyring."_string);
        return;
    }
    auto const& login = logins.value()[*index];
    auto action = request.get_string("action"sv).value_or({});
    JsonObject reply;
    reply.set("origin"sv, login.origin);
    reply.set("username"sv, login.username);
    reply.set("action"sv, action);
    if (action == "copy"sv)
        Application::the().set_clipboard_text(login.password);
    else
        reply.set("password"sv, login.password);
    async_send_message("savedLoginPassword"sv, move(reply));
}

void SettingsUI::request_saved_login_password(JsonValue const& request)
{
    if (!request.is_object())
        return;
    if (!saved_logins_unlocked()) {
        async_send_message("savedLoginsLocked"sv, request);
        return;
    }
    send_saved_login_password(request.as_object());
}

void SettingsUI::unlock_saved_logins(JsonValue const& data)
{
    if (!data.is_object())
        return;
    auto request_object = data.as_object().get_object("request"sv);
    auto request = request_object.has_value() ? Optional<JsonObject> { *request_object } : Optional<JsonObject> {};
    auto finish = [weak_this = make_weak_ptr<SettingsUI>(), request = move(request)](bool is_verified) mutable {
        if (auto self = weak_this.strong_ref())
            self->finish_unlocking_saved_logins(is_verified, request);
    };

    switch (saved_logins_unlock_method()) {
    case SavedLoginsUnlock::System: {
        auto is_export = request.has_value() && request->get_string("action"sv) == "export"sv;
        verify_user_with_system(is_export ? "export your saved passwords"_string : "show your saved passwords"_string, move(finish));
        return;
    }
    case SavedLoginsUnlock::LoginPassword:
        break;
    case SavedLoginsUnlock::Unavailable:
        return;
    }

    auto password = data.as_object().get_string("password"sv);
    if (!password.has_value())
        return;
    // NB: PAM takes a moment to answer a wrong password, on purpose, which the page waits for on a thread of its own.
    auto thread = Threading::Thread::construct("Login password check"sv,
        [main_thread_event_loop = Core::EventLoop::current_weak(), password = password.release_value(), finish = move(finish)]() mutable -> intptr_t {
            auto correct = check_user_password(password);
            main_thread_event_loop->deferred_invoke([finish = move(finish), correct] mutable { finish(correct); });
            return 0;
        });
    thread->start();
    thread->detach();
}

void SettingsUI::finish_unlocking_saved_logins(bool is_verified, Optional<JsonObject> const& request)
{
    if (!is_verified) {
        async_send_message("savedLoginsUnlockFailed"sv, JsonValue {});
        return;
    }
    m_saved_logins_unlocked_until = MonotonicTime::now_coarse() + SAVED_LOGINS_UNLOCK_DURATION;
    async_send_message("savedLoginsUnlocked"sv, JsonValue {});
    if (request.has_value() && request->get_string("action"sv) == "export"sv)
        write_saved_logins_export();
    else if (request.has_value())
        send_saved_login_password(*request);
}

void SettingsUI::update_saved_login(JsonValue const& data)
{
    if (!data.is_object())
        return;
    if (!saved_logins_unlocked()) {
        async_send_message("savedLoginFailed"sv, "The passwords are locked again. Unlock them to save the change."_string);
        return;
    }
    auto const& object = data.as_object();
    auto new_username = object.get_string("newUsername"sv);
    auto new_password = object.get_string("newPassword"sv);
    auto logins = read_saved_logins_from_keyring();
    auto index = logins.is_error() ? Optional<size_t> {} : find_saved_login(logins.value(), object);
    if (!new_username.has_value() || !new_password.has_value() || new_password->is_empty() || !index.has_value()) {
        async_send_message("savedLoginFailed"sv, "Roqu Browser could not change this login."_string);
        return;
    }
    auto& login = logins.value()[*index];
    auto origin = login.origin;
    // A new username that the site already has a login with replaces that one.
    if (*new_username != login.username)
        logins.value().remove_all_matching([&](auto const& other) { return other.origin == origin && other.username == *new_username; });
    index = find_saved_login(logins.value(), object);
    logins.value()[*index].username = new_username.release_value();
    logins.value()[*index].password = new_password.release_value();
    if (write_saved_logins_to_keyring(logins.value()).is_error()) {
        async_send_message("savedLoginFailed"sv, "Roqu Browser could not save the change to the keyring."_string);
        return;
    }
    Application::the().saved_logins_changed();
    load_saved_logins();
}

void SettingsUI::delete_saved_login(JsonValue const& data)
{
    if (!data.is_object())
        return;
    auto logins = read_saved_logins_from_keyring();
    auto index = logins.is_error() ? Optional<size_t> {} : find_saved_login(logins.value(), data.as_object());
    if (index.has_value())
        logins.value().remove(*index);
    if (!index.has_value() || write_saved_logins_to_keyring(logins.value()).is_error()) {
        async_send_message("savedLoginFailed"sv, "Roqu Browser could not remove this login from the keyring."_string);
        return;
    }
    Application::the().saved_logins_changed();
    load_saved_logins();
}

// personal: Settings → Spelling. Where the system checks spelling itself (macOS), only the switch applies.
void SettingsUI::send_spelling_state()
{
    JsonObject state;
    state.set("enabled"sv, Application::settings().spell_checking_enabled());
    auto* checker = DictionarySpellChecker::the();
    state.set("system"sv, checker == nullptr);
    if (checker) {
        auto languages = checker->languages_in_effect();
        JsonArray checked;
        for (auto const& language : languages)
            checked.must_append(language);
        state.set("languages"sv, move(checked));

        auto installed_dictionaries = checker->installed_dictionaries();
        JsonArray installed;
        for (auto const& dictionary : installed_dictionaries) {
            JsonObject entry;
            entry.set("language"sv, dictionary.language);
            entry.set("own"sv, dictionary.is_own);
            installed.must_append(move(entry));
        }
        state.set("installed"sv, move(installed));

        JsonArray downloadable;
        JsonArray downloading;
        for (auto language : DictionarySpellChecker::downloadable_languages()) {
            if (checker->is_downloading(language))
                downloading.must_append(language);
            else if (!installed_dictionaries.first_matching([&](auto const& dictionary) { return dictionary.language == language; }).has_value())
                downloadable.must_append(language);
        }
        state.set("downloadable"sv, move(downloadable));
        state.set("downloading"sv, move(downloading));
        state.set("folder"sv, MUST(String::from_byte_string(DictionarySpellChecker::own_dictionaries_directory())));
    }
    async_send_message("loadSpelling"sv, move(state));
}

void SettingsUI::set_spelling_languages(JsonValue const& data)
{
    auto* checker = DictionarySpellChecker::the();
    if (!checker || !data.is_array())
        return;
    Vector<String> languages;
    data.as_array().for_each([&](JsonValue const& language) {
        if (language.is_string() && !languages.contains_slow(language.as_string()))
            languages.append(language.as_string());
    });
    Application::settings().set_spelling_languages(move(languages));
    checker->reload();
    send_spelling_state();
}

void SettingsUI::download_dictionary(JsonValue const& data)
{
    auto* checker = DictionarySpellChecker::the();
    if (!checker || !data.is_string())
        return;
    auto language = data.as_string();
    checker->download(language, [weak_this = make_weak_ptr<SettingsUI>(), language](Optional<String> error) {
        // A new dictionary is checked right away.
        if (!error.has_value()) {
            if (auto* checker = DictionarySpellChecker::the()) {
                auto languages = checker->languages_in_effect();
                if (!languages.contains_slow(language))
                    languages.append(language);
                Application::settings().set_spelling_languages(move(languages));
                checker->reload();
            }
        }
        auto self = weak_this.strong_ref();
        if (!self)
            return;
        if (error.has_value())
            self->async_send_message("spellingFailed"sv, *error);
        self->send_spelling_state();
    });
    send_spelling_state();
}

void SettingsUI::remove_dictionary(JsonValue const& data)
{
    auto* checker = DictionarySpellChecker::the();
    if (!checker || !data.is_string())
        return;
    if (auto result = checker->remove_own(data.as_string()); result.is_error())
        async_send_message("spellingFailed"sv, MUST(String::formatted("Roqu Browser could not remove the dictionary: {}", result.error())));
    send_spelling_state();
}

// Adding needs no unlock, as it shows nothing; so it never replaces a saved login, which would be an edit.
void SettingsUI::add_saved_login(JsonValue const& data)
{
    if (!data.is_object())
        return;
    auto const& object = data.as_object();
    auto origin = saved_login_origin_of(object.get_string("site"sv).value_or({}));
    auto username = object.get_string("username"sv);
    auto password = object.get_string("password"sv);
    if (!origin.has_value()) {
        async_send_message("savedLoginFailed"sv, "Enter the address of the site, e.g. example.com."_string);
        return;
    }
    if (!username.has_value() || !password.has_value() || password->is_empty()) {
        async_send_message("savedLoginFailed"sv, "Enter the password to save."_string);
        return;
    }
    auto logins = read_saved_logins_from_keyring();
    if (logins.is_error()) {
        async_send_message("savedLoginFailed"sv, "Roqu Browser could not read the saved passwords from the keyring."_string);
        return;
    }
    if (logins.value().find_first_index_if([&](auto const& login) { return login.origin == *origin && login.username == *username; }).has_value()) {
        async_send_message("savedLoginFailed"sv, "A password for this username on this site is saved already. Edit that one instead."_string);
        return;
    }
    logins.value().append({ origin.release_value(), username.release_value(), password.release_value(), 0 });
    if (write_saved_logins_to_keyring(logins.value()).is_error()) {
        async_send_message("savedLoginFailed"sv, "Roqu Browser could not save the login to the keyring."_string);
        return;
    }
    async_send_message("savedLoginAdded"sv, JsonValue {});
    Application::the().saved_logins_changed();
    load_saved_logins();
}

// Writes every password to a plain CSV in Downloads, so the user confirms it each time, even while the list is unlocked.
void SettingsUI::export_saved_logins()
{
    JsonObject request;
    request.set("action"sv, "export"sv);
    async_send_message("savedLoginsLocked"sv, move(request));
}

void SettingsUI::write_saved_logins_export()
{
    auto logins = read_saved_logins_from_keyring();
    if (logins.is_error()) {
        async_send_message("savedLoginFailed"sv, "Roqu Browser could not read the saved passwords from the keyring."_string);
        return;
    }
    auto path = export_saved_logins_csv(logins.value(), Core::StandardPaths::downloads_directory());
    if (path.is_error()) {
        async_send_message("savedLoginFailed"sv, MUST(String::formatted("Roqu Browser could not write the passwords to {}.", Core::StandardPaths::downloads_directory())));
        return;
    }
    async_send_message("savedLoginsExported"sv, MUST(String::from_byte_string(path.value())));
}

void SettingsUI::set_youtube_option(JsonValue const& value)
{
    if (!value.is_object())
        return;
    auto name = value.as_object().get_string("name"sv);
    auto enabled = value.as_object().get_bool("enabled"sv);
    if (!name.has_value() || !enabled.has_value())
        return;

    Application::settings().set_youtube_option(*name, *enabled);
    Application::the().user_script_settings_changed();
    broadcast_settings_change();
}

void SettingsUI::set_cookie_banners(JsonValue const& value)
{
    if (!value.is_object())
        return;
    auto enabled = value.as_object().get_bool("enabled"sv);
    auto accept_all = value.as_object().get_bool("acceptAll"sv);
    if (!enabled.has_value() || !accept_all.has_value())
        return;

    Application::settings().set_cookie_banners(*enabled, *accept_all);
    Application::the().user_script_settings_changed();
    broadcast_settings_change();
}

void SettingsUI::set_content_blocker_enabled_for_site(JsonValue const& value)
{
    if (!value.is_object())
        return;

    auto site = value.as_object().get_string("site"sv);
    auto enabled = value.as_object().get_bool("enabled"sv);
    if (!site.has_value() || !enabled.has_value())
        return;

    if (auto result = Application::settings().set_content_blocker_enabled_for_site(*site, *enabled); result.is_error())
        dbgln("Unable to change content blocking for {}: {}", *site, result.error());
}

void SettingsUI::set_content_blocker_list_enabled(JsonValue const& value)
{
    if (!value.is_object())
        return;

    auto identifier = value.as_object().get_string("identifier"sv);
    auto enabled = value.as_object().get_bool("enabled"sv);
    if (!identifier.has_value() || !enabled.has_value())
        return;

    Application::settings().set_content_blocker_list_enabled(*identifier, *enabled);
    if (*enabled && Application::settings().content_blocker_enabled())
        Application::the().download_content_blocker_list_if_needed({}, *identifier);
}

void SettingsUI::add_custom_content_blocker_subscription(JsonValue const& value)
{
    if (!value.is_string())
        return;

    auto url = URL::Parser::basic_parse(value.as_string());
    if (!url.has_value() || !url->scheme().is_one_of("http"sv, "https"sv)) {
        report_content_blocker_result("subscription"_string, "Enter an HTTP or HTTPS URL."_string);
        return;
    }

    for (auto const& subscription : Application::settings().content_blocker_lists()) {
        if (!subscription.built_in && subscription.url == url) {
            report_content_blocker_result("subscription"_string, "Subscription already added."_string);
            return;
        }
    }

    auto identifier = Application::settings().add_content_blocker_list(url->serialize(), url);
    Application::the().download_content_blocker_list_if_needed({}, identifier);
    report_content_blocker_result("subscription"_string, "Subscription added."_string);
}

void SettingsUI::remove_content_blocker_list(JsonValue const& value)
{
    if (!value.is_string())
        return;

    Application::the().remove_content_blocker_list({}, value.as_string());
}

void SettingsUI::import_local_content_blocker_list(JsonValue const& value)
{
    if (!value.is_object())
        return;

    auto name = value.as_object().get_string("name"sv);
    auto contents = value.as_object().get_string("contents"sv);
    if (!name.has_value() || name->is_empty() || !contents.has_value())
        return;

    if (auto result = Application::the().import_local_content_blocker_list(*name, *contents); result.is_error())
        report_content_blocker_result("import"_string, MUST(String::formatted("Unable to import list: {}", result.error())));
    else
        report_content_blocker_result("import"_string, MUST(String::formatted("{} imported.", *name)));
}

void SettingsUI::set_custom_content_blocker_filters(JsonValue const& value)
{
    if (!value.is_string() || value.as_string().bytes().size() > 4 * MiB)
        return;

    Application::settings().set_custom_content_blocker_filters(value.as_string());
}

void SettingsUI::report_content_blocker_result(String operation, String message)
{
    JsonObject result;
    result.set("operation"sv, move(operation));
    result.set("message"sv, move(message));
    async_send_message("contentBlockerResult"sv, result);
}

void SettingsUI::set_dns_settings(JsonValue const& dns_settings)
{
    auto is_automatic = dns_settings.is_object() && dns_settings.as_object().get_bool("auto"sv).value_or(false);
    Application::settings().set_dns_settings(Settings::parse_dns_settings(dns_settings), false, is_automatic);
}

// Finds the preferred way to ask the DNS server that the page names, { server: string, port: u16 } where a port of 0
// means the default one, and tells the page what it is, if any:
// { asked: { server, port }, detected?: { type: "udp" | "tls" | "https", server: string, port: u16, path?: string } }
void SettingsUI::detect_dns_server(JsonValue const& data)
{
    if (!data.is_object())
        return;

    // The page waits for an answer, so it gets one whatever happens.
    auto report_nothing_detected = [this, &data] {
        JsonObject result;
        result.set("asked"sv, data);
        async_send_message("loadDetectedDNSServer"sv, move(result));
    };

    auto server = data.as_object().get_string("server"sv);
    auto port = data.as_object().get_u16("port"sv);
    if (!server.has_value() || !port.has_value()) {
        report_nothing_detected();
        return;
    }

    auto instance = Application::request_server_manager().browser_instance(Application::default_session());
    if (instance.is_error()) {
        dbgln("Failed to detect the DNS server: {}", instance.error());
        report_nothing_detected();
        return;
    }

    auto& control_client = instance.value()->control_client();
    control_client.detect_dns_server(server->to_byte_string(), *port)
        ->when_resolved([weak_this = make_weak_ptr<SettingsUI>(), asked = data.as_object()](ByteString const& detected) mutable {
            JsonObject result;
            result.set("asked"sv, move(asked));

            if (auto url = URL::Parser::basic_parse(detected); url.has_value() && url->scheme().is_one_of("udp"sv, "tls"sv, "https"sv)) {
                auto host = url->serialized_host().to_byte_string();
                if (host.starts_with('[') && host.ends_with(']'))
                    host = host.substring(1, host.length() - 2);

                JsonObject server;
                server.set("type"sv, url->scheme());
                server.set("server"sv, MUST(String::from_byte_string(host)));
                server.set("port"sv, url->port_or_default());
                if (url->scheme() == "https"sv)
                    server.set("path"sv, url->serialize_path());
                result.set("detected"sv, move(server));
            }

            if (auto self = weak_this.strong_ref())
                self->async_send_message("loadDetectedDNSServer"sv, move(result));
        })
        .when_rejected([weak_this = make_weak_ptr<SettingsUI>(), asked = data.as_object()](Error const& error) mutable {
            dbgln("Failed to detect the DNS server: {}", error);

            JsonObject result;
            result.set("asked"sv, move(asked));

            if (auto self = weak_this.strong_ref())
                self->async_send_message("loadDetectedDNSServer"sv, move(result));
        });
}

}
