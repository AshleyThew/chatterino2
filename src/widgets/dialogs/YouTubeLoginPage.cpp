// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/YouTubeLoginPage.hpp"

#include "providers/youtube/YouTubeCredentials.hpp"
#include "singletons/Settings.hpp"
#include "widgets/dialogs/YouTubeAuthSession.hpp"

#include <QFormLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QStringBuilder>

#include <utility>

namespace {

using namespace Qt::Literals;

QString makeInstructions(bool hasBuildCredentials)
{
    const QString credentials =
        hasBuildCredentials
            ? u"Paste the client ID and secret below, or leave both empty to "
              "use the ones built into this build (then you don't need to "
              "create your own in steps 1\u20135)."_s
            : u"Paste the client ID and secret below."_s;

    return u"<ol>"
           "<li>Open the <a href=\"https://console.cloud.google.com\">Google "
           "Cloud console</a>, signed in with the Google account that manages "
           "your YouTube channel, and create a new project (project picker "
           "\u2192 <b>New project</b>). Don't use this project for anything "
           "else, don't attach a billing account, and don't create an API "
           "key.</li>"
           "<li>Open <b>Google Auth Platform</b> \u2192 <b>Get started</b>. "
           "Enter an app name and your email. For <b>Audience</b>, choose "
           "<b>External</b> (<b>Internal</b> is only offered to Google "
           "Workspace organisations).</li>"
           "<li>On the <b>Audience</b> page, leave the publishing status on "
           "<b>Testing</b> and add your Google account under <b>Test "
           "users</b>. Only the listed users can log in, which keeps strangers "
           "from using your client.<br>"
           "In testing, Google expires the login after 7 days and you have to "
           "log in again. <b>Publish app</b> removes this limit, but then "
           "anyone who has your client ID can log in with their own account "
           "and use up your daily quota.</li>"
           "<li>Go to <b>Clients</b> \u2192 <b>Create client</b> and choose "
           "the application type <b>Desktop app</b>. Copy the client ID and "
           "the client secret (the secret is only shown once).</li>"
           "<li>Go to <b>APIs &amp; Services</b> \u2192 <b>Library</b> "
           "\u2192 <b>YouTube Data API v3</b> and press <b>Enable</b>. Make "
           "sure the same project is selected.</li>"
           "<li>"_s %
           credentials %
           u" Optionally, enter the email of your Google account. Then press "
           "<b>Start</b>.</li>"
           "<li>In the browser, pick your Google account. If Google asks to "
           "\u201cChoose your account or a brand account\u201d, pick the "
           "YouTube channel you stream on. Approve the permission, and keep "
           "this window open until the browser says you can close the "
           "tab.</li>"
           "</ol>"
           "<b>Troubleshooting</b>"
           "<ul>"
           "<li><b>Error 403: client_user_mismatch</b>: Either you picked the "
           "wrong Google account, or the client was created with Google's "
           "\u201cpersonal use\u201d quick setup. Such a client only works "
           "for the account that created it and not for Brand Account "
           "channels. Press <b>Start</b> again and pick the other account, or "
           "create a normal project as described above.</li>"
           "<li><b>Error 403: access_denied</b> or \u201chas not completed "
           "the Google verification process\u201d: Your Google account is not "
           "in the list of test users (step 3).</li>"
           "<li><b>127.0.0.1 refused to connect</b>: This window was closed or "
           "the login was cancelled before the browser finished. Press "
           "<b>Start</b> again and use the new link.</li>"
           "<li><b>Sending says the quota is used up</b>: Each message costs "
           "20 of the project's 10,000 daily units (about 500 messages a day). "
           "The quota resets at midnight Pacific time.</li>"
           "</ul>"_s;
}

}  // namespace

namespace chatterino {

YouTubeLoginPage::YouTubeLoginPage()
    : OAuthLoginPage(u"YouTube"_s)
{
    const auto fallback = youtube::buildCredentials();
    const bool hasFallback = !fallback.clientID.isEmpty();

    auto *root = new QFormLayout(this);

    auto *topLabel = new QLabel(
        u"You only need to log in to send messages. Reading chats works "
        u"without an account."_s);
    topLabel->setWordWrap(true);
    root->addRow(topLabel);

    this->addInstructions(root);
    this->setInstructions(makeInstructions(hasFallback));

    if (hasFallback)
    {
        root->addRow(new QLabel(
            u"Leave the fields empty to use the credentials of this build."_s));
    }

    this->ui.clientID = new QLineEdit;
    this->ui.clientID->setPlaceholderText(
        u"1234-abcd.apps.googleusercontent.com"_s);
    this->ui.clientID->setText(getSettings()->youtubeClientID);
    root->addRow(u"Client ID:"_s, this->ui.clientID);

    this->ui.clientSecret = new QLineEdit;
    this->ui.clientSecret->setEchoMode(QLineEdit::Password);
    this->ui.clientSecret->setText(getSettings()->youtubeClientSecret);
    root->addRow(u"Client Secret:"_s, this->ui.clientSecret);

    this->ui.loginHint = new QLineEdit;
    this->ui.loginHint->setPlaceholderText(u"you@gmail.com (optional)"_s);
    this->ui.loginHint->setText(getSettings()->youtubeLoginHint);
    root->addRow(u"Google account:"_s, this->ui.loginHint);

    auto *startButton = new QPushButton(u"Start"_s);
    root->addRow(startButton);
    QObject::connect(startButton, &QPushButton::clicked, this,
                     &YouTubeLoginPage::startLogin);

    this->addLoginRows(root);

    this->setInstructionsExpanded(!hasFallback &&
                                  this->ui.clientID->text().isEmpty());
}

void YouTubeLoginPage::startLogin()
{
    youtube::ClientCredentials credentials{
        .clientID = this->ui.clientID->text().trimmed(),
        .clientSecret = this->ui.clientSecret->text().trimmed(),
    };
    getSettings()->youtubeClientID = credentials.clientID;
    getSettings()->youtubeClientSecret = credentials.clientSecret;

    if (credentials.clientID.isEmpty())
    {
        credentials = youtube::buildCredentials();
    }
    if (credentials.clientID.isEmpty())
    {
        QMessageBox::warning(this, u"Log in to YouTube"_s,
                             u"Enter a client ID to log in."_s);
        return;
    }

    // Links from the current session stay valid if nothing changed.
    const auto *current = qobject_cast<YouTubeAuthSession *>(this->session());
    if (!current || current->credentials() != credentials)
    {
        this->cancelLogin();
        auto *session = new YouTubeAuthSession(std::move(credentials), this);
        if (!session->isListening())
        {
            this->setStatus(
                u"Failed to start the local server for the login: " %
                session->listenError());
            delete session;
            return;
        }
        this->setSession(session);
    }
    this->openBrowser();
}

QUrl YouTubeLoginPage::authorizeURL()
{
    const auto *session = qobject_cast<YouTubeAuthSession *>(this->session());
    if (!session)
    {
        return {};
    }

    const auto loginHint = this->ui.loginHint->text().trimmed();
    getSettings()->youtubeLoginHint = loginHint;
    return session->authorizeURL(loginHint);
}

}  // namespace chatterino
