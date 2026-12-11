/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibSandbox/Policy.h>

namespace Compositor {

// The process that launches the Compositor reads this as well as the Compositor itself.
// personal: `shader_cache_directory` is where the Compositor keeps the shaders it compiled, the one place it writes to.
inline Sandbox::Policy sandbox_policy(StringView resource_root, Optional<StringView> shader_cache_directory = {})
{
    Sandbox::Policy policy {
        .name = "gpu"sv,
        // Display: the vsync scheduler follows the refresh of each display.
        .system_services = Sandbox::SystemService::Fonts | Sandbox::SystemService::GPU | Sandbox::SystemService::SharedSurfaces | Sandbox::SystemService::Display,
    };
    policy.allow(ByteString::formatted("{}/fonts", resource_root), Sandbox::Access::ReadOnly);
    if (shader_cache_directory.has_value())
        policy.allow(*shader_cache_directory, Sandbox::Access::ReadWrite);
    return policy;
}

}
