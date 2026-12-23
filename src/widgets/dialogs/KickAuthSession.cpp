// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/KickAuthSession.hpp"

#include "Application.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "common/QLogging.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "providers/kick/KickAccount.hpp"
#include "util/Variant.hpp"

#include <QCryptographicHash>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QStringBuilder>
#include <QUrlQuery>

#include <cassert>
#include <cstring>
#include <utility>

namespace {

using namespace chatterino;
using namespace Qt::Literals;

constexpr auto BASE64_OPTS =
    QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals;

QByteArray generateRandomBytes(qsizetype size)
{
    assert((size % 4) == 0);
    QByteArray bytes;
    bytes.resize(size);
    auto *gen = QRandomGenerator::system();
    for (qsizetype i = 0; i < bytes.size() / 4; i++)
    {
        quint32 v = gen->generate();
        std::memcpy(bytes.data() + (i * 4), &v, 4);
    }
    return bytes;
}

QString formatAPIError(const NetworkResult &result)
{
    const auto json = result.parseJson();
    auto error =
        json["error_description"_L1].toString(json["message"_L1].toString());
    if (!error.isEmpty())
    {
        return u"Error: " % error % u" (" % result.formatError() % ')';
    }
    return u"Error: " % result.formatError() % u" (no further information)";
}

}  // namespace

namespace chatterino {

const QString KickAuthSession::REDIRECT_URL = u"http://localhost:38275"_s;

KickAuthSession::KickAuthSession(Credentials credentials, QObject *parent)
    : OAuthLoginSession(
          u"Kick"_s, SERVER_PORT,
          QString::fromLatin1(generateRandomBytes(512).toBase64(BASE64_OPTS)),
          parent)
    , credentials_(std::move(credentials))
    , codeVerifier_(generateRandomBytes(1024).toBase64(BASE64_OPTS))
{
}

const KickAuthSession::Credentials &KickAuthSession::credentials() const
{
    return this->credentials_;
}

QUrl KickAuthSession::authorizeURL() const
{
    const auto challenge = QCryptographicHash::hash(this->codeVerifier_,
                                                    QCryptographicHash::Sha256)
                               .toBase64(BASE64_OPTS);
    const QUrlQuery query{
        {"response_type", "code"},
        {"client_id", this->credentials_.clientID},
        {"redirect_uri", REDIRECT_URL},
        {"scope", "user:read channel:read channel:write chat:write "
                  "moderation:ban moderation:chat_message:manage"},
        {"code_challenge", QString::fromLatin1(challenge)},
        {"code_challenge_method", "S256"},
        {"state", this->state()},
    };
    return {u"https://id.kick.com/oauth/authorize?" %
            query.toString(QUrl::FullyEncoded)};
}

void KickAuthSession::requestToken(const QUrlQuery &redirect)
{
    QUrlQuery payload{
        {"grant_type", "authorization_code"},
        {"client_id", this->credentials_.clientID},
        {"redirect_uri", REDIRECT_URL},
        {"code_verifier", QString::fromLatin1(this->codeVerifier_)},
        {"code", redirect.queryItemValue("code")},
    };
    const auto url = this->applySecretAndProxy(payload);
    NetworkRequest(url, NetworkRequestType::Post)
        .header("Content-Type", "application/x-www-form-urlencoded")
        .hideRequestBody()
        .payload(payload.toString(QUrl::FullyEncoded).toUtf8())
        .timeout(20'000)
        .caller(this)
        .onError([this](const NetworkResult &result) {
            auto error = formatAPIError(result);
            qCWarning(chatterinoKick) << "Getting token failed" << error;
            this->fail(error);
        })
        .onSuccess([this](const NetworkResult &result) {
            this->getAuthenticatedUser(result.parseJson());
        })
        .execute();
}

void KickAuthSession::getAuthenticatedUser(const QJsonObject &tokenData)
{
    qint64 expiresIn = 0;
    auto expiresInVal = tokenData["expires_in"];
    if (expiresInVal.isString())
    {
        expiresIn = expiresInVal.toString().toLongLong();
    }
    else
    {
        expiresIn = expiresInVal.toInteger();
    }

    auto expiresAt = QDateTime::currentDateTimeUtc().addSecs(expiresIn);
    NetworkRequest("https://api.kick.com/public/v1/users")
        .header("Authorization",
                u"Bearer " % tokenData["access_token"_L1].toString())
        .timeout(20'000)
        .caller(this)
        .onError([this](const NetworkResult &result) {
            auto error = formatAPIError(result);
            qCWarning(chatterinoKick) << "Getting user failed" << error;
            this->fail(error);
        })
        .onSuccess([this, tokenData, expiresAt](const NetworkResult &result) {
            const auto obj =
                result.parseJson().value("data"_L1).toArray().at(0).toObject();
            KickAccountData data{
                .username = obj["name"].toString(),
                .userID = static_cast<uint64_t>(obj["user_id"_L1].toInteger()),
                .clientID = this->credentials_.clientID,
                .authToken = tokenData["access_token"_L1].toString(),
                .refreshToken = tokenData["refresh_token"_L1].toString(),
                .expiresAt = expiresAt,
            };
            std::visit(variant::Overloaded{
                           [&](const ClientSecret &s) {
                               data.clientSecret = s.value;
                           },
                           [&](const PublicProxyRef &p) {
                               data.publicProxy = p.value;
                           },
                       },
                       this->credentials_.secretOrProxy);

            data.save();
            getApp()->getAccounts()->kick.reloadUsers();
            getApp()->getAccounts()->kick.currentUsername = data.username;
            this->succeeded();
        })
        .execute();
}

QUrl KickAuthSession::applySecretAndProxy(QUrlQuery &query) const
{
    return std::visit(
        variant::Overloaded{[&](const ClientSecret &s) {
                                query.addQueryItem(u"client_secret"_s, s.value);
                                return u"https://id.kick.com/oauth/token"_s;
                            },
                            [&](const PublicProxyRef &p) {
                                return QString(p.value % u"/oauth/token");
                            }},
        this->credentials_.secretOrProxy);
}

}  // namespace chatterino
