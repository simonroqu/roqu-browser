/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWebView/Settings.h>
#include <UI/Qt/ChromeLayoutSpec.h>

namespace Ladybird {

static ChromeLayoutKind layout_kind(WebView::TabSettings const& settings)
{
    if (settings.vertical_tabs_enabled)
        return settings.everything_in_sidebar ? ChromeLayoutKind::EverythingInSidebar : ChromeLayoutKind::TabsOnSide;
    return settings.compact_top_bar ? ChromeLayoutKind::TabsOnTopCompact : ChromeLayoutKind::TabsOnTop;
}

ChromeLayoutSpec chrome_layout_spec(WebView::TabSettings const& settings)
{
    using enum ChromeElement;

    ChromeLayoutSpec spec;
    spec.kind = layout_kind(settings);
    spec.sidebar_on_right = spec.has_sidebar() && settings.vertical_tabs_position == WebView::VerticalTabsPosition::Right;

    // The toolbar's row, wherever it is: across the window, or in the compact tab strip.
    spec.toolbar_row = { LeadingSidebarSlot, NavigationButtons, AddressField, ExtensionButtons, Extensions, Downloads, Feedback, Update, TrailingSidebarSlot };
    // In the open sidebar, the toolbar's other buttons sit in its footer.
    spec.sidebar_footer = { ExtensionButtons, Extensions, Downloads, Feedback, Update };

    switch (spec.kind) {
    case ChromeLayoutKind::TabsOnTop:
        spec.tab_strip = { RoquButtons, Tabs, Stretch };
        // The toolbar's row is right above the page.
        spec.page_frame.top = false;
        break;
    case ChromeLayoutKind::TabsOnTopCompact:
        spec.tab_strip = { RoquButtons, Toolbar, Tabs, Stretch };
        // The tab strip is right above the page.
        spec.page_frame.top = false;
        spec.page_frame_surface = ChromeSurface::TabStrip;
        break;
    case ChromeLayoutKind::TabsOnSide:
        // The toolbar's row runs across the window, above the page and the sidebar.
        spec.page_frame.top = false;
        spec.page_frame_surface = ChromeSurface::Sidebar;
        // The toolbar's row and the sidebar are one surface, which the page sits in.
        spec.toolbar_row_surface = ChromeSurface::Sidebar;
        // On the left, the Roqu buttons head the sidebar, with its toggle toward the page. On the right, they stay in
        // the toolbar, and all-tabs and the toggle sit where they are beside the collapsed sidebar.
        if (spec.sidebar_on_right)
            spec.sidebar_header = { Stretch, TrailingSidebarSlot };
        else
            spec.sidebar_header = { RoquButtons, Stretch, SidebarToggle };
        break;
    case ChromeLayoutKind::EverythingInSidebar:
        // Nothing runs across the window: the page has the frame all around.
        spec.page_frame_surface = ChromeSurface::Sidebar;
        // The row is laid out as on the left, whichever side the sidebar is on. Its toggle stays in the window's corner.
        spec.sidebar_header = { RoquButtons, Stretch, NavigationButtons };
        break;
    }

    // In focus mode, no bar takes room beside the page: the page has the frame all around, in the color of the strip or
    // the sidebar that shows over it.
    spec.focus_mode = settings.focus_mode;
    if (spec.focus_mode) {
        spec.page_frame = {};
        spec.page_frame_surface = spec.has_sidebar() ? ChromeSurface::Sidebar : ChromeSurface::TabStrip;
    }
    return spec;
}

}
