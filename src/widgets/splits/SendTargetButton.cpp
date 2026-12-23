// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/splits/SendTargetButton.hpp"

#include "Application.hpp"
#include "singletons/Fonts.hpp"
#include "singletons/Theme.hpp"

#include <QFontMetricsF>
#include <QPainter>
#include <QRectF>

#include <cmath>

namespace {

using namespace chatterino;

// All sizes are unscaled
constexpr qreal PADDING = 5;
constexpr qreal ICON_SIZE = 14;
constexpr qreal ICON_SPACING = 4;
constexpr qreal MAX_TEXT_WIDTH = 100;
constexpr qreal MIN_HEIGHT = 18;

constexpr FontStyle FONT_STYLE = FontStyle::ChatMediumSmall;

}  // namespace

namespace chatterino {

SendTargetButton::SendTargetButton(BaseWidget *parent)
    : Button(parent)
{
    this->signalHolder_.managedConnect(getApp()->getFonts()->fontChanged,
                                       [this] {
                                           this->updateLayout();
                                       });
    this->updateLayout();
}

void SendTargetButton::setContent(const QPixmap &icon, const QString &text)
{
    this->icon_ = icon;
    this->text_ = text;
    this->updateLayout();
}

QSize SendTargetButton::sizeHint() const
{
    return {this->width(), static_cast<int>(MIN_HEIGHT * this->scale())};
}

void SendTargetButton::paintContent(QPainter &painter)
{
    const qreal scale = this->scale();
    const qreal height = this->height();
    qreal x = PADDING * scale;

    // Dim the content if the target can't be changed right now
    painter.setOpacity(this->enabled() ? 1.0 : 0.7);

    if (!this->icon_.isNull())
    {
        const qreal size = ICON_SIZE * scale;
        const int pixels =
            static_cast<int>(std::ceil(size * this->devicePixelRatio()));
        const QPixmap scaled =
            this->icon_.scaled(QSize(pixels, pixels), Qt::KeepAspectRatio,
                               Qt::SmoothTransformation);
        painter.drawPixmap(QRectF(x, (height - size) / 2, size, size), scaled,
                           QRectF(scaled.rect()));
        x += size + ICON_SPACING * scale;
    }

    painter.setFont(getApp()->getFonts()->getFont(FONT_STYLE, this->scale()));
    painter.setPen(this->theme->splits.input.text);
    painter.drawText(QRectF(x, 0, this->width() - x, height),
                     Qt::AlignLeft | Qt::AlignVCenter, this->elidedText_);

    painter.setOpacity(1.0);
}

void SendTargetButton::scaleChangedEvent(float newScale)
{
    Button::scaleChangedEvent(newScale);
    this->updateLayout();
}

void SendTargetButton::updateLayout()
{
    const qreal scale = this->scale();
    const auto metrics =
        getApp()->getFonts()->getFontMetrics(FONT_STYLE, this->scale());

    this->elidedText_ = metrics.elidedText(this->text_, Qt::ElideRight,
                                           MAX_TEXT_WIDTH * scale);

    // One extra pixel to account for the text being positioned on subpixels
    qreal width =
        (2 * PADDING * scale) + metrics.horizontalAdvance(this->elidedText_) + 1;
    if (!this->icon_.isNull())
    {
        width += (ICON_SIZE + ICON_SPACING) * scale;
    }

    this->setFixedWidth(static_cast<int>(std::ceil(width)));
    this->update();
}

}  // namespace chatterino
