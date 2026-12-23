// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/YouTubeLoginPage.hpp"

#include "Application.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "common/QLogging.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "providers/youtube/YouTubeAccount.hpp"
#include "providers/youtube/YouTubeApi.hpp"
#include "providers/youtube/YouTubeCredentials.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"
#include "util/HttpServer.hpp"

#include <QApplication>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QRandomGenerator>
#include <QStringBuilder>
#include <QUrlQuery>
#include <QVBoxLayout>

#include <array>
#include <utility>

namespace {

using namespace chatterino;
using namespace Qt::Literals;

const QString SCOPE = u"https://www.googleapis.com/auth/youtube.force-ssl"_s;

/// Generate 256 bits of randomness (43 characters after encoding). For the code
/// verifier, this is the shortest allowed length.
QByteArray generateToken()
{
    std::array<quint32, 8> data{};
    QRandomGenerator::system()->fillRange(data.data(), data.size());
    return QByteArray(reinterpret_cast<const char *>(data.data()), sizeof(data))
        .toBase64(QByteArray::Base64UrlEncoding |
                  QByteArray::OmitTrailingEquals);
}

/// Logs in through the browser. Google redirects to a local server when done.
///
/// See https://developers.google.com/identity/protocols/oauth2/native-app
class YouTubeAuthDialog : public QDialog
{
public:
    YouTubeAuthDialog(youtube::ClientCredentials credentials, QWidget *parent)
        : QDialog(parent)
        , credentials(std::move(credentials))
        , codeVerifier(generateToken())
        , state(QString::fromLatin1(generateToken()))
        , statusLabel(new QLabel(u"Waiting..."_s))
    {
        this->setAttribute(Qt::WA_DeleteOnClose);
        this->setWindowTitle(u"Log in to YouTube"_s);

        auto *server = new HttpServer(0, this);
        server->setHandler([this](const QString &path) {
            return this->handleRequest(path);
        });

        auto *root = new QVBoxLayout(this);
        this->statusLabel->setWordWrap(true);
        this->statusLabel->setTextFormat(Qt::PlainText);
        root->addWidget(this->statusLabel, 1);
        root->addWidget(new QLabel(u"This window will close automatically."_s));

        auto *urlButtonLayout = new QHBoxLayout;
        auto *openUrl = new QPushButton(u"Log in (Opens in browser)"_s);
        urlButtonLayout->addWidget(openUrl, 1);
        auto *copyUrl = new QPushButton(u"Copy URL"_s);
        urlButtonLayout->addWidget(copyUrl, 1);
        root->addLayout(urlButtonLayout);

        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
        root->addWidget(buttons);
        QObject::connect(buttons, &QDialogButtonBox::rejected, this,
                         &QDialog::reject);

        if (server->port() == 0)
        {
            openUrl->setEnabled(false);
            copyUrl->setEnabled(false);
            this->statusLabel->setText(
                u"Failed to start the local server for the login."_s);
            return;
        }
        this->redirectURL =
            u"http://127.0.0.1:" % QString::number(server->port());

        const auto challenge =
            QCryptographicHash::hash(this->codeVerifier,
                                     QCryptographicHash::Sha256)
                .toBase64(QByteArray::Base64UrlEncoding |
                          QByteArray::OmitTrailingEquals);
        const auto query = YouTubeApi::encodeForm({
            {u"response_type"_s, u"code"_s},
            {u"client_id"_s, this->credentials.clientID},
            {u"redirect_uri"_s, this->redirectURL},
            {u"scope"_s, SCOPE},
            {u"access_type"_s, u"offline"_s},
            {u"prompt"_s, u"consent"_s},
            {u"code_challenge"_s, QString::fromLatin1(challenge)},
            {u"code_challenge_method"_s, u"S256"_s},
            {u"state"_s, this->state},
        });
        const auto authURL =
            QUrl::fromEncoded(YouTubeApi::AUTHORIZE_URL.toUtf8() + '?' + query);

        QObject::connect(openUrl, &QPushButton::clicked, this, [authURL] {
            QDesktopServices::openUrl(authURL);
        });
        QObject::connect(copyUrl, &QPushButton::clicked, this, [authURL] {
            QApplication::clipboard()->setText(
                authURL.toString(QUrl::FullyEncoded));
        });
    }

private:
    std::pair<unsigned, QByteArray> handleRequest(const QString &path)
    {
        const auto queryIdx = path.indexOf('?');
        if (queryIdx < 0)
        {
            // e.g. /favicon.ico
            return {404, "Not found"_ba};
        }
        const QUrlQuery query(path.mid(queryIdx + 1));

        if (query.queryItemValue(u"state"_s, QUrl::FullyDecoded) != this->state)
        {
            return {400, "State mismatch!"_ba};
        }
        if (query.hasQueryItem(u"error"_s))
        {
            const auto error =
                query.queryItemValue(u"error"_s, QUrl::FullyDecoded);
            this->statusLabel->setText(
                error == u"access_denied"
                    ? u"The login was denied."_s
                    : QString(u"Failed to log in: " % error));
            return {200, "The login failed. You can close this tab now."_ba};
        }

        const auto code = query.queryItemValue(u"code"_s, QUrl::FullyDecoded);
        if (code.isEmpty())
        {
            return {400, "No code"_ba};
        }
        if (!std::exchange(this->requestedToken, true))
        {
            this->requestToken(code);
        }

        // Don't keep the code in the browser's history.
        return {
            200,
            "<!DOCTYPE html><html><head><title>Chatterino</title></head>"
            "<body><script>history.replaceState(null, '', '/')</script>"
            "You can close this tab now.</body></html>"_ba,
        };
    }

    void fail(const QString &error)
    {
        qCWarning(chatterinoYouTube) << "Failed to log in:" << error;
        this->statusLabel->setText(u"Failed to log in: " % error);
        // Allow another attempt
        this->requestedToken = false;
    }

    void requestToken(const QString &code)
    {
        this->statusLabel->setText(u"Logging in..."_s);

        std::vector<std::pair<QString, QString>> payload{
            {u"grant_type"_s, u"authorization_code"_s},
            {u"client_id"_s, this->credentials.clientID},
            {u"redirect_uri"_s, this->redirectURL},
            {u"code_verifier"_s, QString::fromLatin1(this->codeVerifier)},
            {u"code"_s, code},
        };
        if (!this->credentials.clientSecret.isEmpty())
        {
            payload.emplace_back(u"client_secret"_s,
                                 this->credentials.clientSecret);
        }

        NetworkRequest(QUrl(YouTubeApi::TOKEN_URL), NetworkRequestType::Post)
            .header("Content-Type", "application/x-www-form-urlencoded")
            .payload(YouTubeApi::encodeForm(payload))
            .hideRequestBody()
            .timeout(20'000)
            .caller(this)
            .onError([this](const NetworkResult &result) {
                this->fail(YouTubeApi::formatOAuthError(result));
            })
            .onSuccess([this](const NetworkResult &result) {
                this->getAuthenticatedUser(result.parseJson());
            })
            .execute();
    }

    void getAuthenticatedUser(const QJsonObject &tokenData)
    {
        YouTubeAccountData data{
            .clientID = this->credentials.clientID,
            .clientSecret = this->credentials.clientSecret,
            .authToken = tokenData["access_token"_L1].toString(),
            .refreshToken = tokenData["refresh_token"_L1].toString(),
            .expiresAt = YouTubeApi::expiryFromNow(tokenData["expires_in"_L1]),
        };
        if (data.authToken.isEmpty() || data.refreshToken.isEmpty())
        {
            this->fail(u"Google didn't return a token."_s);
            return;
        }

        // The user can uncheck permissions in the browser.
        if (tokenData.contains("scope"_L1) &&
            !tokenData["scope"_L1].toString().split(' ').contains(SCOPE))
        {
            this->fail(
                u"The permission to use your YouTube account wasn't granted."_s);
            return;
        }

        YouTubeApi::getOwnChannel(
            data.authToken, [self = QPointer<YouTubeAuthDialog>(this),
                             data](const ExpectedStr<YouTubeUser> &user) {
                if (!self)
                {
                    return;
                }
                if (!user)
                {
                    self->fail(user.error());
                    return;
                }

                auto account = data;
                account.channelID = user->channelID;
                account.title = user->title;
                account.handle = user->handle;
                account.save();

                auto &youtube = getApp()->getAccounts()->youtube;
                youtube.reloadUsers();
                youtube.currentID = account.channelID;
                std::ignore = getSettings()->requestSave();

                self->accept();
                self->close();
            });
    }

    youtube::ClientCredentials credentials;
    QByteArray codeVerifier;
    QString state;
    QString redirectURL;
    bool requestedToken = false;

    QLabel *statusLabel;
};

}  // namespace

namespace chatterino {

YouTubeLoginPage::YouTubeLoginPage()
{
    const auto fallback = youtube::buildCredentials();
    const bool hasFallback = !fallback.clientID.isEmpty();

    auto *root = new QFormLayout(this);

    auto *topLabel = new QLabel(
        u"You only need to log in to send messages. Reading chats works "
        u"without an account.<br><br>"
        u"Create a project in the <a "
        u"href=\"https://console.cloud.google.com/\">Google Cloud console</a>, "
        u"enable the <b>YouTube Data API v3</b>, create an OAuth client of the "
        u"type <b>Desktop app</b>, and paste its client ID and secret here. "
        u"While the project is in testing, you also need to add your account "
        u"as "
        u"a test user."_s);
    topLabel->setWordWrap(true);
    topLabel->setOpenExternalLinks(true);
    topLabel->setTextInteractionFlags(Qt::TextBrowserInteraction);
    root->addRow(topLabel);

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

    auto *startButton = new QPushButton(u"Start"_s);
    root->addRow(startButton);
    QObject::connect(startButton, &QPushButton::clicked, this,
                     &YouTubeLoginPage::startLogin);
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

    auto *dialog = new YouTubeAuthDialog(std::move(credentials), this);
    QObject::connect(dialog, &QDialog::accepted, this, [this] {
        this->window()->close();
    });
    dialog->show();
}

void YouTubeLoginPage::paintEvent(QPaintEvent * /*event*/)
{
    QPainter painter(this);
    // The default QFrame background in the fusion theme has very poor contrast
    // on links, because it's bright gray.
    painter.setBrush(getTheme()->window.background);
    painter.setPen({});
    painter.drawRect(this->rect());
}

}  // namespace chatterino
