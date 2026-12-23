// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "widgets/buttons/Button.hpp"

#include <QPixmap>
#include <QSize>
#include <QString>

namespace chatterino {

/// @brief A compact button showing where the next message is sent to.
///
/// It displays an (optional) icon followed by a text. The button is as wide as
/// its content. Texts that are too long are elided.
class SendTargetButton : public Button
{
public:
    SendTargetButton(BaseWidget *parent = nullptr);

    /// @brief Sets the displayed content
    ///
    /// @param icon The icon shown before the text. Not shown if it's null.
    /// @param text The text to show
    void setContent(const QPixmap &icon, const QString &text);

    QSize sizeHint() const override;

protected:
    void paintContent(QPainter &painter) override;
    void scaleChangedEvent(float newScale) override;

private:
    void updateLayout();

    QPixmap icon_;
    QString text_;
    QString elidedText_;
};

}  // namespace chatterino
