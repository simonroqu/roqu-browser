/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibTest/TestCase.h>
#include <LibWeb/Page/UserScripts.h>

static constexpr auto twitch_script = R"~~~(// ==UserScript==
// @name         test
// @match        *://*.twitch.tv/*
// @run-at       document-start
// ==/UserScript==
// @match *://evil.example/*
)~~~"sv;

TEST_CASE(match_patterns)
{
    EXPECT(Web::user_script_matches(twitch_script, "https://www.twitch.tv/somechannel"sv));
    EXPECT(Web::user_script_matches(twitch_script, "https://twitch.tv/"sv));
    EXPECT(!Web::user_script_matches(twitch_script, "https://nottwitch.tv/"sv));
    EXPECT(!Web::user_script_matches(twitch_script, "https://example.com/?q=twitch.tv/"sv));
    // Only the header counts.
    EXPECT(!Web::user_script_matches(twitch_script, "https://evil.example/x"sv));
    // No header, no match.
    EXPECT(!Web::user_script_matches("alert(1);"sv, "https://www.twitch.tv/"sv));
}
