/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/ElidedLabel.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/MiniPlayer.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/TabBar.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/WebContentView.h>

#include <AK/NumericLimits.h>

#include <QBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QSignalBlocker>
#include <QSlider>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <math.h>

namespace Ladybird {

using Web::Bindings::MediaSessionAction;

static constexpr int BUTTON_SIZE = 24;
static constexpr int ICON_SIZE = 16;
static constexpr int CARD_MARGIN = 3;
// As far from the sidebar's edges as the tabs.
static constexpr int CARD_SIDE_MARGIN = 5;
static constexpr int CARD_PADDING = 8;
static constexpr qreal CARD_RADIUS = 10;
static constexpr int SLIDER_HEIGHT = 16;
static constexpr qreal SLIDER_TRACK_HEIGHT = 4;
static constexpr qreal SLIDER_KNOB_RADIUS = 5;
static constexpr int POSITION_UPDATE_INTERVAL_MS = 500;
// The position slider counts in tenths of a second.
static constexpr double POSITION_STEPS_PER_SECOND = 10;

namespace {

// The same rounded square as the sidebar's other buttons.
class PlayerButton final : public QToolButton {
public:
    AK_ALLOC_WITH_KMALLOC;

    using QToolButton::QToolButton;

private:
    virtual void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        ChromeStyle::paint_control_frame(painter, *this);
        QRect icon_rect { (width() - ICON_SIZE) / 2, (height() - ICON_SIZE) / 2, ICON_SIZE, ICON_SIZE };
        icon().paint(&painter, icon_rect, Qt::AlignCenter, isEnabled() ? QIcon::Active : QIcon::Disabled);
    }
};

class PlayerSlider final : public QSlider {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit PlayerSlider(QString const& name, QWidget* parent)
        : QSlider(Qt::Horizontal, parent)
    {
        setAccessibleName(name);
        setToolTip(name);
        setFocusPolicy(Qt::NoFocus);
        setFixedHeight(SLIDER_HEIGHT);
        setMinimumWidth(0);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setAttribute(Qt::WA_Hover);
    }

private:
    virtual QSize minimumSizeHint() const override { return { 0, SLIDER_HEIGHT }; }

    // NB: The style would step toward a press beside the handle, where a player goes right there.
    virtual void mousePressEvent(QMouseEvent* event) override
    {
        event->setAccepted(event->button() == Qt::LeftButton);
        if (!event->isAccepted())
            return;
        setSliderDown(true);
        move_to(event->position().x());
    }

    virtual void mouseMoveEvent(QMouseEvent* event) override
    {
        if (isSliderDown())
            move_to(event->position().x());
    }

    virtual void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton && isSliderDown())
            setSliderDown(false);
        update();
    }

    void move_to(qreal x)
    {
        setSliderPosition(QStyle::sliderValueFromPosition(minimum(), maximum(), qRound(x - SLIDER_KNOB_RADIUS), width() - qRound(2 * SLIDER_KNOB_RADIUS)));
    }

    virtual void paintEvent(QPaintEvent*) override
    {
        auto knob_x = SLIDER_KNOB_RADIUS + QStyle::sliderPositionFromValue(minimum(), maximum(), sliderPosition(), width() - qRound(2 * SLIDER_KNOB_RADIUS));
        auto const& chrome = Theme::chrome(*this);
        auto track_color = chrome.icon;
        track_color.setAlphaF(track_color.alphaF() * 0.2f);

        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        QRectF track { 0, (height() - SLIDER_TRACK_HEIGHT) / 2, static_cast<qreal>(width()), SLIDER_TRACK_HEIGHT };
        painter.setBrush(track_color);
        painter.drawRoundedRect(track, SLIDER_TRACK_HEIGHT / 2, SLIDER_TRACK_HEIGHT / 2);

        auto at_start = value() == minimum();
        auto at_end = value() == maximum();
        auto filled = track;
        filled.setWidth(at_start ? 0 : (at_end ? width() : knob_x));
        painter.setBrush(chrome.icon);
        painter.drawRoundedRect(filled, SLIDER_TRACK_HEIGHT / 2, SLIDER_TRACK_HEIGHT / 2);
        if (underMouse() || isSliderDown())
            painter.drawEllipse(QPointF(knob_x, height() / 2.0), SLIDER_KNOB_RADIUS, SLIDER_KNOB_RADIUS);
    }
};

}

static QString format_time(double seconds)
{
    auto total = static_cast<i64>(seconds);
    auto padded = [](i64 value) { return QString::number(value).rightJustified(2, '0'); };
    if (total >= 3600)
        return QString("%1:%2:%3").arg(total / 3600).arg(padded(total / 60 % 60), padded(total % 60));
    return QString("%1:%2").arg(total / 60).arg(padded(total % 60));
}

static void set_text_color(QWidget& label, QColor const& color)
{
    auto palette = label.palette();
    palette.setColor(QPalette::WindowText, color);
    label.setPalette(palette);
}

MiniPlayer::MiniPlayer(QWidget* parent)
    : QWidget(parent)
{
    setObjectName("LadybirdMiniPlayer");
    // NB: The sidebar gives the player its width, also while it narrows to the collapsed one.
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    setMinimumWidth(0);

    auto small_font = font();
    small_font.setPointSizeF(small_font.pointSizeF() - 1.5);
    small_font.setFeature("tnum", 1);

    m_header = new QWidget(this);
    m_header->setCursor(Qt::PointingHandCursor);
    m_favicon = new QLabel(m_header);
    m_favicon->setFixedSize(ICON_SIZE, ICON_SIZE);
    m_title = new ElidedLabel({}, Qt::ElideRight, m_header);
    m_title->setTextFormat(Qt::PlainText);
    m_subtitle = new ElidedLabel({}, Qt::ElideRight, m_header);
    m_subtitle->setTextFormat(Qt::PlainText);
    m_subtitle->setFont(small_font);
    m_picture_in_picture_button = create_button("Picture in Picture");
    m_close_button = create_button("Pause and close");

    auto* text_layout = new QVBoxLayout;
    text_layout->setSpacing(0);
    text_layout->addWidget(m_title);
    text_layout->addWidget(m_subtitle);
    auto* header_layout = new QHBoxLayout(m_header);
    header_layout->setContentsMargins(0, 0, 0, 0);
    header_layout->setSpacing(0);
    header_layout->addWidget(m_favicon);
    header_layout->addSpacing(8);
    header_layout->addLayout(text_layout, 1);
    header_layout->addWidget(m_picture_in_picture_button);
    header_layout->addWidget(m_close_button);

    m_position_row = new QWidget(this);
    m_position = new QLabel(m_position_row);
    m_position->setFont(small_font);
    m_position_slider = new PlayerSlider("Position", m_position_row);
    m_duration = new QLabel(m_position_row);
    m_duration->setFont(small_font);
    auto* position_layout = new QHBoxLayout(m_position_row);
    position_layout->setContentsMargins(0, 0, 0, 0);
    position_layout->setSpacing(6);
    position_layout->addWidget(m_position);
    position_layout->addWidget(m_position_slider, 1);
    position_layout->addWidget(m_duration);

    m_previous_button = create_button("Previous track");
    m_play_button = create_button("Play");
    m_next_button = create_button("Next track");
    m_mute_button = create_button("Mute tab");
    m_volume_slider = new PlayerSlider("Volume", this);
    m_volume_slider->setRange(0, 100);
    m_volume_slider->setPageStep(5);
    auto* controls_layout = new QHBoxLayout;
    controls_layout->setSpacing(0);
    controls_layout->addWidget(m_previous_button);
    controls_layout->addWidget(m_play_button);
    controls_layout->addWidget(m_next_button);
    m_volume_row = new QWidget(this);
    auto* volume_layout = new QHBoxLayout(m_volume_row);
    volume_layout->setContentsMargins(4, 0, 0, 0);
    volume_layout->setSpacing(0);
    volume_layout->addWidget(m_mute_button);
    volume_layout->addWidget(m_volume_slider, 1);
    controls_layout->addWidget(m_volume_row, 1);

    auto* main_layout = new QVBoxLayout(this);
    main_layout->setSpacing(4);
    main_layout->addWidget(m_header);
    main_layout->addWidget(m_position_row);
    main_layout->addLayout(controls_layout);

    connect(m_picture_in_picture_button, &QToolButton::clicked, this, [this] { send_action(MediaSessionAction::Enterpictureinpicture); });
    connect(m_close_button, &QToolButton::clicked, this, [this] {
        send_action(MediaSessionAction::Pause);
        if (m_tab && on_close)
            on_close(*m_tab);
    });
    connect(m_previous_button, &QToolButton::clicked, this, [this] { send_action(MediaSessionAction::Previoustrack); });
    connect(m_next_button, &QToolButton::clicked, this, [this] { send_action(MediaSessionAction::Nexttrack); });
    connect(m_play_button, &QToolButton::clicked, this, [this] {
        if (m_tab)
            send_action(m_tab->is_playing_media() ? MediaSessionAction::Pause : MediaSessionAction::Play);
    });
    connect(m_mute_button, &QToolButton::clicked, this, [this] {
        if (m_tab && m_tab->is_loaded())
            m_tab->view().toggle_page_mute_state();
    });
    connect(m_volume_slider, &QSlider::valueChanged, this, [this](int value) {
        if (m_tab && m_tab->is_loaded())
            m_tab->view().set_page_volume(static_cast<float>(value) / 100);
    });
    // The media only seeks once the slider is let go, but the time follows the slider.
    connect(m_position_slider, &QSlider::sliderMoved, this, [this](int value) {
        m_position->setText(format_time(value / POSITION_STEPS_PER_SECOND));
    });
    connect(m_position_slider, &QSlider::sliderReleased, this, [this] {
        send_action(MediaSessionAction::Seekto, m_position_slider->value() / POSITION_STEPS_PER_SECOND);
    });
    connect(m_position_slider, &QSlider::actionTriggered, this, [this] {
        // The wheel steps the slider without holding it.
        if (!m_position_slider->isSliderDown())
            send_action(MediaSessionAction::Seekto, m_position_slider->sliderPosition() / POSITION_STEPS_PER_SECOND);
    });

    m_position_timer = new QTimer(this);
    m_position_timer->setInterval(POSITION_UPDATE_INTERVAL_MS);
    connect(m_position_timer, &QTimer::timeout, this, &MiniPlayer::update_position);

    set_compact(false);
    hide();
}

QToolButton* MiniPlayer::create_button(QString const& name)
{
    auto* button = new PlayerButton(this);
    button->setFixedSize(BUTTON_SIZE, BUTTON_SIZE);
    button->setFocusPolicy(Qt::NoFocus);
    button->setCursor(Qt::ArrowCursor);
    button->setToolTip(name);
    button->setAccessibleName(name);
    return button;
}

void MiniPlayer::show_tab(Tab* tab)
{
    m_tab = tab;
    if (!tab || !tab->is_loaded() || !tab->view().media_session().has_value()) {
        m_position_timer->stop();
        hide();
        return;
    }
    update_contents();
    show();
}

void MiniPlayer::set_compact(bool compact)
{
    m_compact = compact;
    auto horizontal_padding = compact ? 0 : CARD_SIDE_MARGIN + CARD_PADDING;
    auto vertical_padding = compact ? CARD_MARGIN + 4 : CARD_MARGIN + CARD_PADDING - 2;
    layout()->setContentsMargins(horizontal_padding, vertical_padding, horizontal_padding, vertical_padding);
    m_header->setVisible(!compact);
    m_volume_row->setVisible(!compact);
    // The rest depends on what the tab plays.
    if (m_tab)
        update_contents();
}

void MiniPlayer::recreate_icons()
{
    if (m_tab)
        update_contents();
}

void MiniPlayer::send_action(MediaSessionAction action, Optional<double> seek_time)
{
    if (m_tab && m_tab->is_loaded())
        m_tab->view().media_session_action(action, seek_time);
}

void MiniPlayer::update_contents()
{
    if (!m_tab || !m_tab->is_loaded() || !m_tab->view().media_session().has_value())
        return;
    auto& view = m_tab->view();
    auto const& session = *view.media_session();
    auto const& chrome = Theme::chrome(*this);
    auto palette = Theme::chrome_palette(*this);
    auto supports = [&](MediaSessionAction action) { return session.supported_actions.contains_slow(action); };

    auto title = session.title.is_empty() ? m_tab->title() : qstring_from_ak_string(session.title);
    auto subtitle = session.artist.is_empty() ? qstring_from_ak_string(view.url().serialized_host()) : qstring_from_ak_string(session.artist);
    m_title->setText(title);
    m_subtitle->setText(subtitle);
    m_subtitle->setVisible(!subtitle.isEmpty());
    auto icon = m_tab->tab_icon();
    if (icon.isNull())
        icon = create_chrome_icon(ChromeIcon::Globe, palette);
    m_favicon->setPixmap(icon.pixmap(QSize(ICON_SIZE, ICON_SIZE), devicePixelRatioF()));
    m_header->setToolTip(title.toHtmlEscaped());
    set_text_color(*m_title, chrome.text);
    for (auto* label : { static_cast<QLabel*>(m_subtitle), m_position, m_duration })
        set_text_color(*label, chrome.muted);

    auto playing = m_tab->is_playing_media();
    auto play_text = playing ? QStringLiteral("Pause") : QStringLiteral("Play");
    m_play_button->setIcon(create_chrome_icon(playing ? ChromeIcon::Pause : ChromeIcon::Play, palette));
    m_play_button->setAccessibleName(play_text);
    m_play_button->setToolTip(m_compact ? QString("%1: %2").arg(play_text, title).toHtmlEscaped() : play_text);
    m_previous_button->setIcon(create_chrome_icon(ChromeIcon::PreviousTrack, palette));
    m_previous_button->setVisible(!m_compact && supports(MediaSessionAction::Previoustrack));
    m_next_button->setIcon(create_chrome_icon(ChromeIcon::NextTrack, palette));
    m_next_button->setVisible(!m_compact && supports(MediaSessionAction::Nexttrack));
    m_picture_in_picture_button->setIcon(create_chrome_icon(ChromeIcon::PictureInPicture, palette));
    // The title has the whole row until the pointer is over the player.
    m_picture_in_picture_button->setVisible(underMouse() && supports(MediaSessionAction::Enterpictureinpicture));
    m_close_button->setVisible(underMouse());
    m_close_button->setIcon(create_chrome_icon(ChromeIcon::Close, palette));

    auto muted = view.page_mute_state() == Web::HTML::MuteState::Muted;
    auto mute_text = muted ? QStringLiteral("Unmute tab") : QStringLiteral("Mute tab");
    m_mute_button->setIcon(create_chrome_icon(muted ? ChromeIcon::VolumeMuted : ChromeIcon::Volume, palette));
    m_mute_button->setToolTip(mute_text);
    m_mute_button->setAccessibleName(mute_text);
    if (!m_volume_slider->isSliderDown()) {
        QSignalBlocker blocker { m_volume_slider };
        m_volume_slider->setValue(qRound(view.page_volume() * 100));
    }

    // A live stream has no end to seek toward.
    auto has_position = session.position.has_value() && isfinite(session.position->duration) && session.position->duration > 0;
    m_position_row->setVisible(!m_compact && has_position);
    m_position_slider->setEnabled(supports(MediaSessionAction::Seekto));
    if (has_position && !m_compact)
        update_position();
    if (has_position && !m_compact && playing)
        m_position_timer->start();
    else
        m_position_timer->stop();
    update();
}

void MiniPlayer::update_position()
{
    if (!m_tab || !m_tab->is_loaded() || m_position_slider->isSliderDown())
        return;
    auto const& session = m_tab->view().media_session();
    if (!session.has_value() || !session->position.has_value())
        return;
    auto const& state = *session->position;
    auto position = state.position;
    if (m_tab->is_playing_media())
        position += (MonotonicTime::now() - state.last_position_updated_time).to_seconds_f64() * state.playback_rate;
    // NB: The slider counts in an int, which a duration the page made up may not fit.
    auto duration = clamp(state.duration, 0.0, NumericLimits<int>::max() / POSITION_STEPS_PER_SECOND);
    position = position >= 0 ? min(position, duration) : 0;

    QSignalBlocker blocker { m_position_slider };
    m_position_slider->setRange(0, static_cast<int>(duration * POSITION_STEPS_PER_SECOND));
    m_position_slider->setSingleStep(static_cast<int>(5 * POSITION_STEPS_PER_SECOND));
    m_position_slider->setValue(static_cast<int>(position * POSITION_STEPS_PER_SECOND));
    m_position->setText(format_time(position));
    m_duration->setText(format_time(duration));
}

void MiniPlayer::paintEvent(QPaintEvent*)
{
    auto margin = m_compact ? 2 : CARD_SIDE_MARGIN;
    auto card = QRectF(rect()).adjusted(margin, CARD_MARGIN, -margin, -CARD_MARGIN);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    paint_selected_vertical_tab(painter, Theme::chrome_palette(*this), card, CARD_RADIUS);
}

void MiniPlayer::enterEvent(QEnterEvent*)
{
    update_contents();
}

void MiniPlayer::leaveEvent(QEvent*)
{
    update_contents();
}

// NB: The press is taken so that it doesn't move the window, as a press on the empty sidebar does.
void MiniPlayer::mousePressEvent(QMouseEvent* event)
{
    event->setAccepted(event->button() == Qt::LeftButton);
}

void MiniPlayer::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton || m_compact || !m_header->geometry().contains(event->position().toPoint()))
        return;
    if (m_tab && on_open_tab)
        on_open_tab(*m_tab);
}

}
