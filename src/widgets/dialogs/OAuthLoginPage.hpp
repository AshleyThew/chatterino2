// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QPointer>
#include <QUrl>
#include <QWidget>

class QFormLayout;
class QLabel;
class QPushButton;
class QScrollArea;
class QToolButton;

namespace chatterino {

class OAuthLoginSession;

/// A page of the login dialog that logs in through the browser.
///
/// The page owns the login attempt and shows its progress.
class OAuthLoginPage : public QWidget
{
    Q_OBJECT

public:
    /// @param platformName Shown to the user (e.g. "YouTube")
    explicit OAuthLoginPage(QString platformName);

    const QString &platformName() const;

    /// Would closing this page cancel a login?
    bool hasLoginInProgress() const;
    void cancelLogin();

Q_SIGNALS:
    /// The user is logged in and the account was saved.
    void loginFinished();

protected:
    /// Add a collapsible section with detailed instructions
    void addInstructions(QFormLayout *layout);
    /// @param html Rich text, links are opened in the browser
    void setInstructions(const QString &html);
    void setInstructionsExpanded(bool expanded);

    /// Add the status and the buttons to control the login
    void addLoginRows(QFormLayout *layout);

    /// The current session (might be null)
    OAuthLoginSession *session() const;

    /// Replace the current session. The new session must be listening.
    void setSession(OAuthLoginSession *session);

    void setStatus(const QString &status);

    /// Grow the dialog if this page needs more space. To be used after changing
    /// the content.
    ///
    /// @param shrink Remove unused space as well
    void ensureFits(bool shrink = false);

    /// Open the login of the current session in the browser
    void openBrowser();

    /// The URL to log in with the current session
    virtual QUrl authorizeURL() = 0;

    void showEvent(QShowEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    void refreshButtons();

    QString platformName_;
    QPointer<OAuthLoginSession> session_;

    QToolButton *instructionsButton_;
    QScrollArea *instructionsArea_;
    QLabel *instructionsLabel_;

    QLabel *statusLabel_;
    QPushButton *openButton_;
    QPushButton *copyButton_;
    QPushButton *cancelButton_;
};

}  // namespace chatterino
