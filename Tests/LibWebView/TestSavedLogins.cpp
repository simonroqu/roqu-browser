/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibWebView/SavedLogins.h>

static constexpr auto zen_csv = "\xEF\xBB\xBF\"url\",\"username\",\"password\",\"httpRealm\",\"formActionOrigin\",\"guid\",\"timeCreated\",\"timeLastUsed\",\"timePasswordChanged\"\r\n"
                                "\"https://example.com\",\"old\",\"pw1\",,\"https://example.com\",\"{a}\",\"1\",\"100\",\"1\"\r\n"
                                "\"https://example.com\",\"new\",\"p\"\"w,2\nline\",,\"https://example.com\",\"{b}\",\"1\",\"200\",\"1\"\r\n"
                                "\"http://legacy.test:8080\",\"me\",\"pw3\",,\"\",\"{c}\",\"1\",\"1\",\"1\"\r\n"
                                "\"https://auth.test\",\"me\",\"pw4\",\"Realm\",,\"{d}\",\"1\",\"1\",\"1\"\r\n"
                                "\"chrome://FirefoxAccounts\",\"me\",\"pw5\",\"Firefox Accounts credentials\",,\"{e}\",\"1\",\"1\",\"1\"\r\n"sv;

static URL::URL url(StringView string)
{
    return URL::Parser::basic_parse(string).release_value();
}

TEST_CASE(firefox_csv)
{
    auto logins = TRY_OR_FAIL(WebView::parse_login_csv(zen_csv));
    EXPECT_EQ(logins.size(), 3u);
    EXPECT_EQ(logins[0].origin, "https://example.com"sv);
    EXPECT_EQ(logins[1].password, "p\"w,2\nline"sv);
    EXPECT_EQ(logins[1].last_used_ms, 200);
    EXPECT_EQ(logins[2].origin, "http://legacy.test:8080"sv);

    EXPECT(WebView::parse_login_csv("\"url\",\"username\"\n\"unterminated"sv).is_error());
}

TEST_CASE(other_browsers_csv)
{
    auto chrome = TRY_OR_FAIL(WebView::parse_login_csv("name,url,username,password,note\nexample.com,https://example.com/login,me,pw,\n"sv));
    EXPECT_EQ(chrome.size(), 1u);
    EXPECT_EQ(chrome[0].origin, "https://example.com"sv);

    auto safari = TRY_OR_FAIL(WebView::parse_login_csv("Title,URL,Username,Password,Notes,OTPAuth\nx,https://a.test/,me,pw,,\n"sv));
    EXPECT_EQ(safari.size(), 1u);
    EXPECT_EQ(safari[0].password, "pw"sv);

    auto bitwarden = TRY_OR_FAIL(WebView::parse_login_csv("folder,favorite,type,name,notes,fields,reprompt,login_uri,login_username,login_password,login_totp\n,,login,x,,,0,https://b.test,me,pw,\n,,note,y,,,0,,,,\n"sv));
    EXPECT_EQ(bitwarden.size(), 1u);
    EXPECT_EQ(bitwarden[0].origin, "https://b.test"sv);

    EXPECT(WebView::parse_login_csv("a,b\n1,2\n"sv).is_error());
}

TEST_CASE(round_trip_and_merge)
{
    auto logins = TRY_OR_FAIL(WebView::parse_login_csv(zen_csv));
    auto stored = TRY_OR_FAIL(WebView::parse_saved_logins(WebView::serialize_saved_logins(logins)));
    EXPECT_EQ(stored.size(), 3u);
    EXPECT_EQ(stored[1].password, logins[1].password);

    WebView::merge_saved_logins(stored, { { "https://example.com"_string, "old"_string, "changed"_string, 300 } });
    EXPECT_EQ(stored.size(), 3u);
    EXPECT_EQ(stored.last().password, "changed"sv);
}

TEST_CASE(fill_script)
{
    auto logins = TRY_OR_FAIL(WebView::parse_login_csv(zen_csv));

    // The account used last wins, and the password is escaped as a JSON string.
    auto script = WebView::saved_login_fill_script(logins, url("https://example.com/login"sv));
    EXPECT(script.has_value());
    EXPECT(script->contains("\"username\":\"new\""sv));
    EXPECT(script->contains("\"password\":\"p\\\"w,2\\nline\""sv));
    EXPECT(!script->contains("pw1"sv));

    // http logins fill https pages of the same host, not the other way around.
    EXPECT(WebView::saved_login_fill_script(logins, url("https://legacy.test:8080/"sv)).has_value());
    EXPECT(!WebView::saved_login_fill_script(logins, url("http://example.com/"sv)).has_value());

    // No other origin gets a login, not even a subdomain.
    EXPECT(!WebView::saved_login_fill_script(logins, url("https://evil.example.com/"sv)).has_value());
    EXPECT(!WebView::saved_login_fill_script(logins, url("https://auth.test/"sv)).has_value());
    EXPECT(!WebView::saved_login_fill_script(logins, url("about:blank"sv)).has_value());
}
