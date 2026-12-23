// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/OAuthLoginPage.hpp"

#include "singletons/Theme.hpp"
#include "util/Clipboard.hpp"
#include "widgets/dialogs/OAuthLoginSession.hpp"

#include <QDesktopServices>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QStringBuilder>
#include <QToolButton>

#include <utility>

namespace chatterino {

using namespace Qt::Literals;

OAuthLoginPage::OAuthLoginPage(QString platformName)
    : platformName_(std::move(platformName))
    , instructionsButton_(new QToolButton(this))
    , instructionsArea_(new QScrollArea(this))
    , instructionsLabel_(new QLabel)
    , statusLabel_(new QLabel(this))
    , openButton_(new QPushButton(u"Open browser"_s, this))
    , copyButton_(new QPushButton(u"Copy login link"_s, this))
    , cancelButton_(new QPushButton(u"Cancel login"_s, this))
{
    this->instructionsButton_->setText(u"Setup instructions"_s);
    this->instructionsButton_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    this->instructionsButton_->setAutoRaise(true);
    this->instructionsButton_->setCheckable(true);
    QObject::connect(this->instructionsButton_, &QToolButton::toggled, this,
                     [this](bool expanded) {
                         this->instructionsButton_->setArrowType(
                             expanded ? Qt::DownArrow : Qt::RightArrow);
                         this->instructionsArea_->setVisible(expanded);
                         this->ensureFits(true);
                     });

    this->instructionsLabel_->setWordWrap(true);
    this->instructionsLabel_->setTextFormat(Qt::RichText);
    this->instructionsLabel_->setOpenExternalLinks(true);
    this->instructionsLabel_->setTextInteractionFlags(
        Qt::TextBrowserInteraction);
    this->instructionsLabel_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    this->instructionsLabel_->setContentsMargins(4, 4, 4, 4);
    this->instructionsArea_->setWidget(this->instructionsLabel_);
    this->instructionsArea_->setWidgetResizable(true);
    this->instructionsArea_->setHorizontalScrollBarPolicy(
        Qt::ScrollBarAlwaysOff);
    // The dialog has to fit on small screens, so longer texts are scrolled.
    this->instructionsArea_->setFixedHeight(
        this->instructionsLabel_->fontMetrics().lineSpacing() * 13);
    // Use the background of the page (see paintEvent)
    this->instructionsArea_->viewport()->setAutoFillBackground(false);
    this->instructionsLabel_->setAutoFillBackground(false);

    this->instructionsButton_->setArrowType(Qt::RightArrow);
    this->instructionsArea_->hide();

    this->statusLabel_->setWordWrap(true);
    // This contains text from the network.
    this->statusLabel_->setTextFormat(Qt::PlainText);
    this->statusLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    this->statusLabel_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    // The dialog has a fixed size, so reserve some space for longer texts.
    this->statusLabel_->setMinimumHeight(
        this->statusLabel_->fontMetrics().lineSpacing() * 4);
    // Keep the lines of the instructions at a readable length.
    this->statusLabel_->setMinimumWidth(
        this->statusLabel_->fontMetrics().averageCharWidth() * 85);

    // Pressing enter in one of the inputs must never cancel the login.
    this->cancelButton_->setAutoDefault(false);

    QObject::connect(this->openButton_, &QPushButton::clicked, this,
                     &OAuthLoginPage::openBrowser);
    QObject::connect(this->copyButton_, &QPushButton::clicked, this, [this] {
        if (this->session_)
        {
            crossPlatformCopy(
                this->authorizeURL().toString(QUrl::FullyEncoded));
        }
    });
    QObject::connect(this->cancelButton_, &QPushButton::clicked, this,
                     &OAuthLoginPage::cancelLogin);

    this->setStatus(u"Press Start to log in with your browser."_s);
    this->refreshButtons();
}

const QString &OAuthLoginPage::platformName() const
{
    return this->platformName_;
}

bool OAuthLoginPage::hasLoginInProgress() const
{
    return !this->session_.isNull();
}

void OAuthLoginPage::cancelLogin()
{
    if (!this->session_)
    {
        return;
    }

    // Not using deleteLater() to free the port immediately.
    delete this->session_;
    this->setStatus(u"Login cancelled. Old browser links no longer work; press "
                    "Start for a new one."_s);
    this->refreshButtons();
}

void OAuthLoginPage::addInstructions(QFormLayout *layout)
{
    layout->addRow(this->instructionsButton_);
    layout->addRow(this->instructionsArea_);
}

void OAuthLoginPage::setInstructions(const QString &html)
{
    this->instructionsLabel_->setText(html);
}

void OAuthLoginPage::setInstructionsExpanded(bool expanded)
{
    this->instructionsButton_->setChecked(expanded);
}

void OAuthLoginPage::addLoginRows(QFormLayout *layout)
{
    layout->addRow(this->statusLabel_);

    auto *buttons = new QHBoxLayout;
    buttons->addWidget(this->openButton_, 1);
    buttons->addWidget(this->copyButton_, 1);
    buttons->addWidget(this->cancelButton_, 1);
    layout->addRow(buttons);
}

OAuthLoginSession *OAuthLoginPage::session() const
{
    return this->session_;
}

void OAuthLoginPage::setSession(OAuthLoginSession *session)
{
    assert(session && session->isListening());

    delete this->session_;
    this->session_ = session;
    QObject::connect(session, &OAuthLoginSession::statusChanged, this,
                     &OAuthLoginPage::setStatus);
    QObject::connect(
        session, &OAuthLoginSession::failed, this, [this](const auto &error) {
            this->setStatus(error % u"\nYou can try again with the same link.");
        });
    QObject::connect(session, &OAuthLoginSession::succeeded, this,
                     [this, session] {
                         // We're called by the session
                         session->deleteLater();
                         this->session_ = nullptr;
                         this->setStatus(u"Logged in."_s);
                         this->refreshButtons();
                         this->loginFinished();
                     });
    this->refreshButtons();
}

void OAuthLoginPage::setStatus(const QString &status)
{
    this->statusLabel_->setText(status);
    this->ensureFits();
}

void OAuthLoginPage::ensureFits(bool shrink)
{
    // The user can't resize the dialog and layouts don't grow windows for
    // wrapped text, so long texts would be cut off.
    auto *window = this->window();
    auto *layout = window->layout();
    if (window == this || !window->isVisible() || !layout)
    {
        return;
    }

    // Otherwise, the parents are only notified later (or not at all if this
    // page isn't visible), and the height would be outdated.
    for (QWidget *widget = this; widget != nullptr;
         widget = widget == window ? nullptr : widget->parentWidget())
    {
        if (widget->layout())
        {
            widget->layout()->invalidate();
        }
        widget->updateGeometry();
    }

    if (shrink)
    {
        // Update the minimum size of the window
        layout->activate();
    }
    const auto height = layout->totalHeightForWidth(window->width());
    if (height > window->height() || (shrink && height < window->height()))
    {
        window->resize(window->width(), height);
    }
}

void OAuthLoginPage::openBrowser()
{
    // While requesting the token, there's nothing left to do in the browser.
    if (!this->session_ || this->session_->isRequestingToken())
    {
        return;
    }

    if (QDesktopServices::openUrl(this->authorizeURL()))
    {
        this->session_->announceWaiting();
    }
    else
    {
        this->setStatus(u"Failed to open the browser. Copy the login link and "
                        "open it manually. Keep this window open."_s);
    }
}

void OAuthLoginPage::refreshButtons()
{
    const bool active = this->hasLoginInProgress();
    this->openButton_->setEnabled(active);
    this->copyButton_->setEnabled(active);
    this->cancelButton_->setEnabled(active);
}

void OAuthLoginPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    this->ensureFits();
}

void OAuthLoginPage::paintEvent(QPaintEvent * /*event*/)
{
    QPainter painter(this);
    // The default QFrame background in the fusion theme has very poor contrast
    // on links, because it's bright gray.
    painter.setBrush(getTheme()->window.background);
    painter.setPen({});
    painter.drawRect(this->rect());
}

}  // namespace chatterino
