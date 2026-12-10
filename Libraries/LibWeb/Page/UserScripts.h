/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/String.h>
#include <AK/Vector.h>
#include <LibWeb/Export.h>
#include <LibWeb/Forward.h>

namespace Web {

// Greasemonkey-style user scripts, run in the page's realm before any of the page's own scripts (@run-at document-start).
// Only the @match / @include header keys are honoured; everything else (@grant, @run-at, ...) is ignored.
WEB_API void set_user_scripts(Vector<String>);
WEB_API void run_user_scripts(DOM::Document&);
// personal: the content blocker's scriptlets in a new frame's initial about:blank document, which no navigation brings.
WEB_API void run_content_blocker_scriptlets_in_initial_about_blank(DOM::Document&, DOM::Document const& creator);
WEB_API bool user_script_matches(StringView source, StringView url);

}
