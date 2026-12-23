/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <Services/Hub/View.h>
#include <UI/Qt/Popover.h>

class QComboBox;
class QLabel;
class QPushButton;

namespace Ladybird {

// personal: Translates the page: the language to translate it into, which the user picks and confirms.
class TranslationPopover final : public Popover {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit TranslationPopover(QWidget* parent);

    void set_state(Hub::ViewState const&);
    void update_chrome_style(QPalette const&);

    Function<void(String language)> on_translate;
    Function<void()> on_show_original;

private:
    virtual void showEvent(QShowEvent*) override;

    QComboBox* m_language_picker { nullptr };
    QLabel* m_note { nullptr };
    QPushButton* m_show_original_button { nullptr };
};

}
