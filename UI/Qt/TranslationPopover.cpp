/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/QuickSort.h>
#include <LibUnicode/DisplayNames.h>
#include <LibWebView/LocalTranslator.h>
#include <UI/Qt/BookmarkDialog.h>
#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/TranslationPopover.h>

#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace Ladybird {

static constexpr int POPOVER_WIDTH = 320;

// NB: The parts have the names of the bookmark popover's, whose look this one shares.
TranslationPopover::TranslationPopover(QWidget* parent)
    : Popover(parent)
{
    setAccessibleName("Translate page");
    card().setObjectName("LadybirdBookmarkPopover");
    card().setFixedWidth(POPOVER_WIDTH);

    auto* layout = new QVBoxLayout(&card());
    layout->setContentsMargins(14, 14, 14, 14);
    layout->setSpacing(12);

    auto* title = new QLabel("Translate page", &card());
    title->setObjectName("LadybirdBookmarkPopoverTitle");
    layout->addWidget(title);

    auto* language_layout = new QVBoxLayout;
    language_layout->setSpacing(5);
    auto* label = new QLabel("Translate into", &card());
    label->setObjectName("LadybirdBookmarkPopoverLabel");
    language_layout->addWidget(label);

    m_language_picker = create_bookmark_folder_picker(&card(), {}, {}, {});
    m_language_picker->clear();
    m_language_picker->setObjectName("LadybirdBookmarkPopoverFolder");
    m_language_picker->setAttribute(Qt::WA_LayoutUsesWidgetRect);
    m_language_picker->setAccessibleName("Translate into");
    m_language_picker->setMaxVisibleItems(12);
    label->setBuddy(m_language_picker);
    Vector<QPair<QString, QString>> languages;
    for (auto language : WebView::LocalTranslator::languages()) {
        auto name = Unicode::language_display_name("en"sv, language, Unicode::LanguageDisplay::Dialect);
        languages.append({ name.has_value() ? qstring_from_ak_string(name->to_utf8()) : qstring_from_ak_string(language), qstring_from_ak_string(language) });
    }
    quick_sort(languages, [](auto const& a, auto const& b) { return a.first.localeAwareCompare(b.first) < 0; });
    for (auto const& [name, language] : languages)
        m_language_picker->addItem(name, language);
    language_layout->addWidget(m_language_picker);
    layout->addLayout(language_layout);

    m_note = new QLabel(&card());
    m_note->setObjectName("LadybirdBookmarkPopoverLabel");
    m_note->setWordWrap(true);
    layout->addWidget(m_note);

    auto* buttons = new QHBoxLayout;
    buttons->setContentsMargins(0, 2, 0, 0);
    buttons->setSpacing(8);
    auto add_button = [&](QString const& text, QString const& object_name) {
        auto* button = new QPushButton(text, &card());
        button->setObjectName(object_name);
        button->setAccessibleName(text);
        button->setAttribute(Qt::WA_LayoutUsesWidgetRect);
        buttons->addWidget(button);
        return button;
    };
    m_show_original_button = add_button("Show original", "LadybirdBookmarkPopoverRemove");
    QObject::connect(m_show_original_button, &QPushButton::clicked, this, [this] {
        close();
        if (on_show_original)
            on_show_original();
    });
    buttons->addStretch(1);
    QObject::connect(add_button("Cancel", "LadybirdBookmarkPopoverRemove"), &QPushButton::clicked, this, [this] { close(); });
    auto* translate_button = add_button("Translate", "LadybirdBookmarkPopoverDone");
    translate_button->setDefault(true);
    QObject::connect(translate_button, &QPushButton::clicked, this, [this] {
        close();
        if (on_translate)
            on_translate(ak_string_from_qstring(m_language_picker->currentData().toString()));
    });
    layout->addLayout(buttons);
}

void TranslationPopover::set_state(Hub::ViewState const& state)
{
    auto index = m_language_picker->findData(qstring_from_ak_string(state.translation_language));
    if (index < 0)
        index = m_language_picker->findData(qstring_from_ak_string(WebView::primary_language_subtag(state.translation_language)));
    m_language_picker->setCurrentIndex(max(index, 0));

    m_note->setText(state.translation_problem.has_value()
            ? qstring_from_ak_string(*state.translation_problem)
            : QStringLiteral("Pages are translated on this computer. A language is downloaded the first time it is needed."));
    m_show_original_button->setVisible(state.is_translated);
    card().layout()->activate();
    // NB: A label that wraps only knows its height for a width.
    m_note->setFixedHeight(m_note->heightForWidth(POPOVER_WIDTH - 30));
    adjustSize();
}

void TranslationPopover::showEvent(QShowEvent* event)
{
    Popover::showEvent(event);
    m_language_picker->setFocus();
}

void TranslationPopover::update_chrome_style(QPalette const& palette)
{
    setPalette(palette);
    setStyleSheet(ChromeStyle::bookmark_popover_style_sheet(palette));
    m_language_picker->ensurePolished();
}

}
