/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/Optional.h>
#include <AK/kmalloc.h>
#include <LibWebCommon/MediaSession/MediaSessionState.h>
#include <QPointer>
#include <QWidget>

class QLabel;
class QSlider;
class QTimer;
class QToolButton;

namespace Ladybird {

class ElidedLabel;
class Tab;

// personal: A card at the bottom of the sidebar that controls what a tab in the background is playing.
class MiniPlayer final : public QWidget {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit MiniPlayer(QWidget* parent);

    // Shows what the tab plays as it is now, or hides the player without a tab.
    void show_tab(Tab*);
    // The collapsed sidebar only has room for the play button.
    void set_compact(bool);
    void recreate_icons();

    Function<void(Tab&)> on_open_tab;
    Function<void(Tab&)> on_close;

private:
    virtual void paintEvent(QPaintEvent*) override;
    virtual void enterEvent(QEnterEvent*) override;
    virtual void leaveEvent(QEvent*) override;
    virtual void mousePressEvent(QMouseEvent*) override;
    virtual void mouseReleaseEvent(QMouseEvent*) override;

    QToolButton* create_button(QString const& name);
    void send_action(Web::Bindings::MediaSessionAction, Optional<double> seek_time = {});
    void update_contents();
    void update_position();

    QPointer<Tab> m_tab;
    bool m_compact { false };

    QWidget* m_header { nullptr };
    QWidget* m_position_row { nullptr };
    QWidget* m_volume_row { nullptr };
    QLabel* m_favicon { nullptr };
    ElidedLabel* m_title { nullptr };
    ElidedLabel* m_subtitle { nullptr };
    QToolButton* m_picture_in_picture_button { nullptr };
    QToolButton* m_close_button { nullptr };
    QLabel* m_position { nullptr };
    QSlider* m_position_slider { nullptr };
    QLabel* m_duration { nullptr };
    QToolButton* m_previous_button { nullptr };
    QToolButton* m_play_button { nullptr };
    QToolButton* m_next_button { nullptr };
    QToolButton* m_mute_button { nullptr };
    QSlider* m_volume_slider { nullptr };
    QTimer* m_position_timer { nullptr };
};

}
