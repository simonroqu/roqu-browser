/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/LexicalPath.h>
#include <LibCore/Directory.h>
#include <LibCore/File.h>
#include <LibCore/StandardPaths.h>
#include <LibCore/System.h>
#include <LibFileSystem/FileSystem.h>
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

TEST_CASE(export_csv_imports_again)
{
    auto logins = TRY_OR_FAIL(WebView::parse_login_csv(zen_csv));
    auto directory = LexicalPath::join(Core::StandardPaths::tempfile_directory(), ByteString::formatted("roqu-export-test-{}", Core::System::getpid())).string();
    MUST(Core::Directory::create(directory, Core::Directory::CreateDirectories::Yes, 0700));
    auto path = TRY_OR_FAIL(WebView::export_saved_logins_csv(logins, directory));
    auto file = TRY_OR_FAIL(Core::File::open(path, Core::File::OpenMode::Read));
    auto csv = TRY_OR_FAIL(file->read_until_eof());
    auto exported = TRY_OR_FAIL(WebView::parse_login_csv(StringView { csv.bytes() }));
    file->close();
    MUST(FileSystem::remove(directory, FileSystem::RecursionMode::Allowed));

    EXPECT_EQ(exported.size(), logins.size());
    for (size_t i = 0; i < logins.size(); ++i) {
        EXPECT_EQ(exported[i].origin, logins[i].origin);
        EXPECT_EQ(exported[i].username, logins[i].username);
        EXPECT_EQ(exported[i].password, logins[i].password);
    }
}

TEST_CASE(origin_of_typed_site)
{
    EXPECT_EQ(WebView::saved_login_origin_of(" accounts.bahn.de/login "sv), "https://accounts.bahn.de"_string);
    EXPECT_EQ(WebView::saved_login_origin_of("http://192.168.1.1:8080/"sv), "http://192.168.1.1:8080"_string);
    EXPECT(!WebView::saved_login_origin_of("file:///etc/passwd"sv).has_value());
    EXPECT(!WebView::saved_login_origin_of(""sv).has_value());
}

TEST_CASE(fill_script)
{
    auto logins = TRY_OR_FAIL(WebView::parse_login_csv(zen_csv));

    // Both accounts are listed, the one used last first, and the password is escaped as a JSON string.
    auto script = WebView::saved_login_fill_script(logins, url("https://example.com/login"sv));
    EXPECT(script.has_value());
    auto newer = script->find_byte_offset("\"username\":\"new\""sv);
    auto older = script->find_byte_offset("\"username\":\"old\""sv);
    EXPECT(newer.has_value() && older.has_value() && *newer < *older);
    EXPECT(script->contains("\"password\":\"p\\\"w,2\\nline\""sv));
    EXPECT(script->contains("\"host\":\"example.com\""sv));

    // http logins fill https pages of the same host, not the other way around.
    EXPECT(WebView::saved_login_fill_script(logins, url("https://legacy.test:8080/"sv)).has_value());
    EXPECT(!WebView::saved_login_fill_script(logins, url("http://example.com/"sv)).has_value());

    // The other hosts of a site share its logins (accounts.example.com logs in for www.example.com), other sites don't.
    EXPECT(WebView::saved_login_fill_script(logins, url("https://accounts.example.com/"sv)).has_value());
    EXPECT(!WebView::saved_login_fill_script(logins, url("https://example.org/"sv)).has_value());
    EXPECT(!WebView::saved_login_fill_script(logins, url("https://auth.test/"sv)).has_value());
    EXPECT(!WebView::saved_login_fill_script(logins, url("about:blank"sv)).has_value());
}

TEST_CASE(submitted_login_change)
{
    auto logins = TRY_OR_FAIL(WebView::parse_login_csv(zen_csv));
    using Kind = WebView::SubmittedLoginChange::Kind;

    // A saved login changes nothing, also on another host of its site.
    EXPECT_EQ(WebView::submitted_login_change(logins, url("https://example.com/"sv), "old"sv, "pw1"sv).kind, Kind::None);
    EXPECT_EQ(WebView::submitted_login_change(logins, url("https://accounts.example.com/"sv), "old"sv, "pw1"sv).kind, Kind::None);

    // Another password for a saved username updates that login.
    auto change = WebView::submitted_login_change(logins, url("https://example.com/"sv), "old"sv, "changed"sv);
    EXPECT_EQ(change.kind, Kind::Update);
    EXPECT_EQ(change.updated_index, 0u);

    // Another username is a new account.
    EXPECT_EQ(WebView::submitted_login_change(logins, url("https://example.com/"sv), "third"sv, "pw"sv).kind, Kind::New);

    // Its site is what logins are shared within.
    EXPECT_EQ(WebView::saved_login_site(url("https://accounts.bahn.de/auth"sv)), "bahn.de"sv);
    EXPECT_EQ(WebView::saved_login_site(url("http://192.168.1.1:8080/"sv)), "192.168.1.1:8080"sv);
}
