// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/youtube/YouTubeAccount.hpp"

#include "common/ChatterinoSetting.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "common/QLogging.hpp"
#include "providers/youtube/YouTubeApi.hpp"
#include "singletons/Settings.hpp"

#include <algorithm>
#include <limits>
#include <tuple>
#include <utility>

namespace {

using namespace Qt::Literals;

const QString LOGIN_EXPIRED =
    u"Your YouTube login expired. Please log in again."_s;

}  // namespace

namespace chatterino {

using namespace Qt::Literals;
using namespace std::chrono_literals;

std::optional<YouTubeAccountData> YouTubeAccountData::loadRaw(
    const std::string &key)
{
    const auto basePath = "/youtubeAccounts/" + key;
    YouTubeAccountData data{
        .channelID = QStringSetting::get(basePath + "/channelID").trimmed(),
        .title = QStringSetting::get(basePath + "/title").trimmed(),
        .handle = QStringSetting::get(basePath + "/handle").trimmed(),
        .clientID = QStringSetting::get(basePath + "/clientID").trimmed(),
        .clientSecret =
            QStringSetting::get(basePath + "/clientSecret").trimmed(),
        .authToken = QStringSetting::get(basePath + "/authToken").trimmed(),
        .refreshToken =
            QStringSetting::get(basePath + "/refreshToken").trimmed(),
        .expiresAt = QDateTime::fromString(
            QStringSetting::get(basePath + "/expiresAt"), Qt::ISODate),
    };

    if (data.channelID.isEmpty() || data.title.isEmpty() ||
        data.clientID.isEmpty() || data.refreshToken.isEmpty())
    {
        return std::nullopt;
    }
    return data;
}

void YouTubeAccountData::save() const
{
    const auto basePath =
        "/youtubeAccounts/uid" + this->channelID.toStdString();
    QStringSetting::set(basePath + "/channelID", this->channelID);
    QStringSetting::set(basePath + "/title", this->title);
    QStringSetting::set(basePath + "/handle", this->handle);
    QStringSetting::set(basePath + "/clientID", this->clientID);
    QStringSetting::set(basePath + "/clientSecret", this->clientSecret);
    QStringSetting::set(basePath + "/authToken", this->authToken);
    QStringSetting::set(basePath + "/refreshToken", this->refreshToken);
    QStringSetting::set(basePath + "/expiresAt",
                        this->expiresAt.toString(Qt::ISODate));
    std::ignore = getSettings()->requestSave();
}

YouTubeAccount::YouTubeAccount(YouTubeAccountData data)
    : Account(ProviderId::YouTube)
    , data_(std::move(data))
{
}

YouTubeAccount::~YouTubeAccount() = default;

bool YouTubeAccount::update(const YouTubeAccountData &data)
{
    const auto asTuple = [](const YouTubeAccountData &d) {
        return std::tie(d.channelID, d.title, d.handle, d.clientID,
                        d.clientSecret, d.authToken, d.refreshToken,
                        d.expiresAt);
    };
    if (asTuple(this->data_) == asTuple(data))
    {
        return false;
    }
    if (this->data_.refreshToken != data.refreshToken ||
        this->data_.authToken != data.authToken)
    {
        // The user logged in again.
        this->loginExpired_ = false;
    }
    this->data_ = data;
    return true;
}

QString YouTubeAccount::toString() const
{
    if (this->data_.handle.isEmpty())
    {
        return this->data_.title;
    }
    return this->data_.title % u" (@" % this->data_.handle % ')';
}

bool YouTubeAccount::expiresIn(std::chrono::seconds duration) const
{
    return this->data_.authToken.isEmpty() ||
           !this->data_.expiresAt.isValid() ||
           this->data_.expiresAt <=
               QDateTime::currentDateTimeUtc().addSecs(duration.count());
}

void YouTubeAccount::withToken(TokenCallback cb, const QString &rejectedToken)
{
    if (this->isAnonymous())
    {
        cb(makeUnexpected(u"You're not logged in."_s));
        return;
    }

    const bool rejected =
        !rejectedToken.isEmpty() && rejectedToken == this->data_.authToken;
    if (!rejected && !this->expiresIn(30s))
    {
        cb(this->data_.authToken);
        return;
    }

    if (this->loginExpired_)
    {
        cb(makeUnexpected(LOGIN_EXPIRED));
        return;
    }

    this->pendingCallbacks_.emplace_back(std::move(cb));
    this->doRefresh();
}

void YouTubeAccount::refreshIfNeeded()
{
    if (this->isAnonymous() || this->loginExpired_ ||
        !this->expiresIn(CHECK_REFRESH_INTERVAL + 60s))
    {
        return;
    }
    this->doRefresh();
}

void YouTubeAccount::markRemoved()
{
    this->removed_ = true;
}

void YouTubeAccount::doRefresh()
{
    if (this->refreshing_)
    {
        return;
    }
    this->refreshing_ = true;

    std::vector<std::pair<QString, QString>> payload{
        {u"grant_type"_s, u"refresh_token"_s},
        {u"refresh_token"_s, this->data_.refreshToken},
        {u"client_id"_s, this->data_.clientID},
    };
    if (!this->data_.clientSecret.isEmpty())
    {
        payload.emplace_back(u"client_secret"_s, this->data_.clientSecret);
    }

    auto weak = this->weak_from_this();
    const auto refreshToken = this->data_.refreshToken;
    NetworkRequest(YouTubeApi::TOKEN_URL, NetworkRequestType::Post)
        .header("Content-Type", "application/x-www-form-urlencoded")
        .hideRequestBody()
        .payload(YouTubeApi::encodeForm(payload))
        .timeout(20'000)
        .onSuccess([weak, refreshToken](const NetworkResult &res) {
            auto self = weak.lock();
            if (!self)
            {
                return;
            }
            if (self->data_.refreshToken != refreshToken)
            {
                // The user logged in again in the meantime.
                self->finishRefresh(self->data_.authToken);
                return;
            }

            const auto json = res.parseJson();
            const auto token = json["access_token"_L1].toString();
            if (token.isEmpty())
            {
                self->finishRefresh(
                    makeUnexpected(u"Google didn't return an access token."_s));
                return;
            }

            self->data_.authToken = token;
            // Google only sends a refresh token if it changed.
            self->data_.refreshToken =
                json["refresh_token"_L1].toString(self->data_.refreshToken);
            self->data_.expiresAt =
                YouTubeApi::expiryFromNow(json["expires_in"_L1]);
            if (!self->removed_)
            {
                self->data_.save();
            }
            qCDebug(chatterinoYouTube) << "[Refresh] Successful, next expiry:"
                                       << self->data_.expiresAt;
            self->finishRefresh(token);
        })
        .onError([weak, refreshToken](const NetworkResult &res) {
            auto self = weak.lock();
            if (!self)
            {
                return;
            }
            if (self->data_.refreshToken != refreshToken)
            {
                // The user logged in again in the meantime.
                self->finishRefresh(self->data_.authToken);
                return;
            }
            const auto error = YouTubeApi::formatOAuthError(res);
            qCWarning(chatterinoYouTube)
                << "Failed to refresh" << self->username() << error;

            if (res.parseJson()["error"_L1].toString() == u"invalid_grant")
            {
                // Trying again won't help until the user logs in again.
                self->loginExpired_ = true;
                self->finishRefresh(makeUnexpected(LOGIN_EXPIRED));
                self->loginRejected.invoke();
                return;
            }
            self->finishRefresh(makeUnexpected(
                QString(u"Failed to refresh the YouTube login. " % error)));
        })
        .execute();
}

void YouTubeAccount::finishRefresh(const ExpectedStr<QString> &result)
{
    this->refreshing_ = false;
    for (const auto &cb : std::exchange(this->pendingCallbacks_, {}))
    {
        cb(result);
    }
}

}  // namespace chatterino
