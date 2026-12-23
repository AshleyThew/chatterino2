// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/YouTubeAuthSession.hpp"

#include "Application.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "common/QLogging.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "providers/youtube/YouTubeAccount.hpp"
#include "providers/youtube/YouTubeApi.hpp"
#include "singletons/Settings.hpp"

#include <QCryptographicHash>
#include <QPointer>
#include <QRandomGenerator>
#include <QStringBuilder>
#include <QUrlQuery>

#include <array>
#include <utility>
#include <vector>

namespace {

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

}  // namespace

namespace chatterino {

YouTubeAuthSession::YouTubeAuthSession(youtube::ClientCredentials credentials,
                                       QObject *parent)
    : OAuthLoginSession(u"Google"_s, 0, QString::fromLatin1(generateToken()),
                        parent)
    , credentials_(std::move(credentials))
    , codeVerifier_(generateToken())
    , redirectURL_(u"http://127.0.0.1:" % QString::number(this->port()))
{
}

const youtube::ClientCredentials &YouTubeAuthSession::credentials() const
{
    return this->credentials_;
}

QUrl YouTubeAuthSession::authorizeURL(const QString &loginHint) const
{
    const auto challenge = QCryptographicHash::hash(this->codeVerifier_,
                                                    QCryptographicHash::Sha256)
                               .toBase64(QByteArray::Base64UrlEncoding |
                                         QByteArray::OmitTrailingEquals);
    std::vector<std::pair<QString, QString>> params{
        {u"response_type"_s, u"code"_s},
        {u"client_id"_s, this->credentials_.clientID},
        {u"redirect_uri"_s, this->redirectURL_},
        {u"scope"_s, SCOPE},
        {u"access_type"_s, u"offline"_s},
        // Always ask which account to use, the browser's default one is
        // often not the one that can use this client.
        {u"prompt"_s, u"select_account consent"_s},
        {u"code_challenge"_s, QString::fromLatin1(challenge)},
        {u"code_challenge_method"_s, u"S256"_s},
        {u"state"_s, this->state()},
    };
    if (!loginHint.isEmpty())
    {
        params.emplace_back(u"login_hint"_s, loginHint);
    }
    return QUrl::fromEncoded(YouTubeApi::AUTHORIZE_URL.toUtf8() + '?' +
                             YouTubeApi::encodeForm(params));
}

void YouTubeAuthSession::requestToken(const QUrlQuery &redirect)
{
    std::vector<std::pair<QString, QString>> payload{
        {u"grant_type"_s, u"authorization_code"_s},
        {u"client_id"_s, this->credentials_.clientID},
        {u"redirect_uri"_s, this->redirectURL_},
        {u"code_verifier"_s, QString::fromLatin1(this->codeVerifier_)},
        {u"code"_s, redirect.queryItemValue(u"code"_s, QUrl::FullyDecoded)},
    };
    if (!this->credentials_.clientSecret.isEmpty())
    {
        payload.emplace_back(u"client_secret"_s,
                             this->credentials_.clientSecret);
    }

    const auto onFailure = [this](const QString &error) {
        qCWarning(chatterinoYouTube) << "Failed to log in:" << error;
        this->fail(u"Failed to log in: " % error);
    };

    NetworkRequest(QUrl(YouTubeApi::TOKEN_URL), NetworkRequestType::Post)
        .header("Content-Type", "application/x-www-form-urlencoded")
        .payload(YouTubeApi::encodeForm(payload))
        .hideRequestBody()
        .timeout(20'000)
        .caller(this)
        .onError([onFailure](const NetworkResult &result) {
            onFailure(YouTubeApi::formatOAuthError(result));
        })
        .onSuccess([this](const NetworkResult &result) {
            this->getAuthenticatedUser(result.parseJson());
        })
        .execute();
}

void YouTubeAuthSession::getAuthenticatedUser(const QJsonObject &tokenData)
{
    YouTubeAccountData data{
        .clientID = this->credentials_.clientID,
        .clientSecret = this->credentials_.clientSecret,
        .authToken = tokenData["access_token"_L1].toString(),
        .refreshToken = tokenData["refresh_token"_L1].toString(),
        .expiresAt = YouTubeApi::expiryFromNow(tokenData["expires_in"_L1]),
    };
    if (data.authToken.isEmpty() || data.refreshToken.isEmpty())
    {
        this->fail(u"Failed to log in: Google didn't return a token."_s);
        return;
    }

    // The user can uncheck permissions in the browser.
    if (tokenData.contains("scope"_L1) &&
        !tokenData["scope"_L1].toString().split(' ').contains(SCOPE))
    {
        this->fail(u"Failed to log in: The permission to use your YouTube "
                   "account wasn't granted."_s);
        return;
    }

    YouTubeApi::getOwnChannel(
        data.authToken, [self = QPointer<YouTubeAuthSession>(this),
                         data](const ExpectedStr<YouTubeUser> &user) {
            if (!self)
            {
                return;
            }
            if (!user)
            {
                qCWarning(chatterinoYouTube)
                    << "Failed to get the authenticated user:" << user.error();
                self->fail(u"Failed to log in: " % user.error());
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

            self->succeeded();
        });
}

}  // namespace chatterino
