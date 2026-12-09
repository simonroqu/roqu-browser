/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Types.h>
#include <AK/Vector.h>

namespace WebView {

struct TabSettings;

}

namespace Ladybird {

// personal: What the window's chrome is made of in each layout, in one place.
//
// A layout says which bars the window has, and which elements sit in each bar, in order. The chrome is built from these
// lists rather than from rules for particular layouts, so a new layout, or moving an element to another bar, only
// changes the lists here.

enum class ChromeLayoutKind : u8 {
    // The tab strip across the top, with the toolbar in a row below it.
    TabsOnTop,
    // The tab strip across the top, with the toolbar in it, before the tabs.
    TabsOnTopCompact,
    // The tabs in a sidebar, below the toolbar's row across the top.
    TabsOnSide,
    // The tabs and the toolbar in a sidebar that runs the window's full height. Collapsed, it is all the chrome there is.
    EverythingInSidebar,
};

enum class ChromeElement : u8 {
    // The window's minimize, maximize and close buttons, where the window draws them itself.
    WindowControls,
    // The Roqu menu button, with the all-tabs button beside it.
    RoquButtons,
    // While the sidebar is collapsed, the toolbar holds the Roqu menu and a leading sidebar's toggle here.
    LeadingSidebarSlot,
    // The all-tabs button and a trailing sidebar's toggle.
    TrailingSidebarSlot,
    // The open sidebar's own toggle.
    SidebarToggle,
    // Back, forward and reload.
    NavigationButtons,
    AddressField,
    // A button for each extension that the user shows in the toolbar.
    ExtensionButtons,
    // The menu with all extensions.
    Extensions,
    Downloads,
    Feedback,
    // Shown while there is an update to offer.
    Update,
    // The whole toolbar, as one element of the tab strip.
    Toolbar,
    // The tabs, followed by the new tab button.
    Tabs,
    // Free room, which takes up whatever width the others leave.
    Stretch,
};

// Which edges of the page get the frame around it. An edge that meets a bar across the page's side has none, so the
// page sits right against that bar.
struct PageFrameEdges {
    bool top { true };
    bool right { true };
    bool bottom { true };
    bool left { true };

    bool operator==(PageFrameEdges const&) const = default;
};

// The chrome's surfaces, whose colors the theme gives.
enum class ChromeSurface : u8 {
    TabStrip,
    Toolbar,
    Sidebar,
};

struct ChromeLayoutSpec {
    ChromeLayoutKind kind { ChromeLayoutKind::TabsOnTop };
    bool sidebar_on_right { false };

    // The bars and what is in them, from the leading edge to the trailing one. The window's own controls are added at
    // whichever end the platform puts them.
    Vector<ChromeElement> tab_strip;
    Vector<ChromeElement> toolbar_row;
    Vector<ChromeElement> sidebar_footer;
    // The open sidebar's top row, beside the toolbar's row or at the window's top. The window's controls are added at
    // the window's edge when the sidebar holds them.
    Vector<ChromeElement> sidebar_header;

    PageFrameEdges page_frame;
    // The frame takes the color of the bar the page meets, so the two look like one surface.
    ChromeSurface page_frame_surface { ChromeSurface::Toolbar };
    // The color of the toolbar's own row across the window.
    ChromeSurface toolbar_row_surface { ChromeSurface::Toolbar };
    // The chrome is hidden, and comes back over the page while the pointer is at its edge of the window.
    bool focus_mode { false };

    bool has_sidebar() const { return kind == ChromeLayoutKind::TabsOnSide || kind == ChromeLayoutKind::EverythingInSidebar; }
    bool has_tab_strip() const { return !has_sidebar(); }
    // The toolbar is a row of its own across the window, above the page.
    bool has_toolbar_row() const { return kind == ChromeLayoutKind::TabsOnTop || kind == ChromeLayoutKind::TabsOnSide; }
    bool toolbar_in_tab_strip() const { return kind == ChromeLayoutKind::TabsOnTopCompact; }
    // The open sidebar holds the toolbar; the collapsed one leaves no toolbar row.
    bool toolbar_in_sidebar() const { return kind == ChromeLayoutKind::EverythingInSidebar; }

    bool operator==(ChromeLayoutSpec const&) const = default;
};

ChromeLayoutSpec chrome_layout_spec(WebView::TabSettings const&);

}
