/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/GenericShorthands.h>
#include <LibCore/BrowserVersion.h>
#include <LibWebView/Application.h>
#include <UI/Qt/ChromeLayout.h>
#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/LadybirdButton.h>

#include <QFocusEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>

namespace Ladybird {

static constexpr int TILE_HEIGHT = 26;
// NB: The button is as tall as the tab row it sits in on the strip.
static constexpr int TILE_VERTICAL_MARGIN = 4;
// The button is only the logo, the statue head on its pink tile, with no frame or chevron around it.
static constexpr QSizeF LOGOMARK_SIZE { TILE_HEIGHT, TILE_HEIGHT };
static constexpr qreal PRIVATE_GLYPH_SIZE = 20;

static QSize tile_size()
{
    return LOGOMARK_SIZE.toSize();
}

// The private glyph is a domino mask with its eye holes cut out, drawn in a 16 px box scaled to its size.
static void paint_private_glyph(QPainter& painter, QPointF center, QColor const& color)
{
    QPainterPath glyph;
    glyph.setFillRule(Qt::OddEvenFill);
    glyph.moveTo(8, 5.3);
    glyph.cubicTo(9.7, 4.5, 12, 4.1, 13.9, 4.4);
    glyph.cubicTo(14.8, 4.6, 15.1, 5.4, 15, 6.6);
    glyph.cubicTo(14.8, 9.6, 13.5, 11.8, 11.2, 11.8);
    glyph.cubicTo(9.8, 11.8, 8.9, 10.9, 8, 9.9);
    glyph.cubicTo(7.1, 10.9, 6.2, 11.8, 4.8, 11.8);
    glyph.cubicTo(2.5, 11.8, 1.2, 9.6, 1, 6.6);
    glyph.cubicTo(0.9, 5.4, 1.2, 4.6, 2.1, 4.4);
    glyph.cubicTo(4, 4.1, 6.3, 4.5, 8, 5.3);
    glyph.closeSubpath();
    glyph.moveTo(3.1, 7.3);
    glyph.cubicTo(3.5, 8.7, 5.7, 9.1, 6.7, 7.9);
    glyph.cubicTo(6.5, 6.6, 4.1, 6.2, 3.1, 7.3);
    glyph.closeSubpath();
    glyph.moveTo(12.9, 7.3);
    glyph.cubicTo(12.5, 8.7, 10.3, 9.1, 9.3, 7.9);
    glyph.cubicTo(9.5, 6.6, 11.9, 6.2, 12.9, 7.3);
    glyph.closeSubpath();

    painter.save();
    painter.translate(center - QPointF(PRIVATE_GLYPH_SIZE / 2, PRIVATE_GLYPH_SIZE / 2));
    painter.scale(PRIVATE_GLYPH_SIZE / 16, PRIVATE_GLYPH_SIZE / 16);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawPath(glyph);
    painter.restore();
}

LadybirdButton::LadybirdButton(WebView::IsPrivate is_private, QWidget* parent)
    : QToolButton(parent)
    , m_is_private(is_private)
{
    setObjectName("LadybirdButton");
    setAccessibleName(is_private == WebView::IsPrivate::Yes ? BROWSER_NAME " menu, private window" : BROWSER_NAME " menu");
    setToolTip(is_private == WebView::IsPrivate::Yes ? BROWSER_NAME " menu, private window" : BROWSER_NAME " menu");
    setFocusPolicy(Qt::TabFocus);
    // With no frame or hover fill, the hand is what says the logo can be clicked.
    setCursor(Qt::PointingHandCursor);
    setPopupMode(QToolButton::InstantPopup);
    setFixedSize(sizeHint());
}

QSize LadybirdButton::sizeHint() const
{
    auto tile = tile_size();
    return { tile.width() + (2 * LADYBIRD_BUTTON_FOCUS_RING_ROOM), tile.height() + (2 * TILE_VERTICAL_MARGIN) };
}

QRect LadybirdButton::tile_rect() const
{
    auto tile = tile_size();
    return { QPoint((width() - tile.width()) / 2, ((height() - tile.height()) / 2) + m_tile_vertical_offset), tile };
}

// NB: On the tab strip, the button sits on the same line as the tabs, a little below the middle of its own height.
void LadybirdButton::set_tile_vertical_offset(int offset)
{
    if (m_tile_vertical_offset == offset)
        return;
    m_tile_vertical_offset = offset;
    update();
}

void LadybirdButton::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    // The button fades back in an inactive window.
    painter.setOpacity(ChromeStyle::window_activity(*this) == ChromeStyle::WindowActivity::Inactive ? 0.55 : 1.0);

    // A private window shows its glyph in place of the logo.
    QRectF tile_rect { this->tile_rect() };
    auto mark_center = tile_rect.center();
    if (m_is_private == WebView::IsPrivate::Yes) {
        paint_private_glyph(painter, mark_center, QColor(0xd8c8ff));
    } else {
        // While the menu is open, the head looks surprised: big eyes and an open mouth.
        auto device_pixel_ratio = devicePixelRatioF();
        if (m_logo.isNull() || !qFuzzyCompare(m_logo.devicePixelRatio(), device_pixel_ratio)) {
            auto load = [&](char const* path) {
                auto device_size = (LOGOMARK_SIZE * device_pixel_ratio).toSize();
                auto pixmap = QPixmap(path).scaled(device_size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                pixmap.setDevicePixelRatio(device_pixel_ratio);
                return pixmap;
            };
            m_logo = load(":/Icons/roqu-browser.png");
            m_logo_open = load(":/Icons/roqu-browser-surprised.png");
        }
        painter.drawPixmap(tile_rect.topLeft(), isDown() ? m_logo_open : m_logo);
    }

    // Focus is ringed only when it came from the keyboard.
    if (hasFocus() && m_has_keyboard_focus) {
        painter.setOpacity(1);
        ChromeStyle::paint_focus_ring(painter, tile_rect, ChromeStyle::CONTROL_FRAME_RADIUS);
    }
}

void LadybirdButton::focusInEvent(QFocusEvent* event)
{
    m_has_keyboard_focus = first_is_one_of(event->reason(), Qt::TabFocusReason, Qt::BacktabFocusReason, Qt::ShortcutFocusReason);
    QToolButton::focusInEvent(event);
}

// Menus open as the button is pressed, so pressing, dragging to an item and releasing chooses it.
void LadybirdButton::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        show_menu();
        return;
    }
    QToolButton::mousePressEvent(event);
}

void LadybirdButton::keyPressEvent(QKeyEvent* event)
{
    if (first_is_one_of(event->key(), Qt::Key_Select, Qt::Key_Space, Qt::Key_Return, Qt::Key_Enter, Qt::Key_Down)) {
        show_menu();
        return;
    }
    QToolButton::keyPressEvent(event);
}

void LadybirdButton::show_menu()
{
    auto* menu = this->menu();
    if (!menu)
        return;

    setDown(true);
    // The menu hangs from the tile's bottom left corner, a few points below it.
    auto tile = tile_size();
    auto tile_bottom_left = QPoint((width() - tile.width()) / 2, (height() + tile.height()) / 2 + 4);
    QPointer<LadybirdButton> button = this;
    menu->exec(mapToGlobal(tile_bottom_left));
    if (!button)
        return;
    setDown(false);
}

}
