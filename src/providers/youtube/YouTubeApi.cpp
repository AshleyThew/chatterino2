// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/youtube/YouTubeApi.hpp"

#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "common/QLogging.hpp"
#include "providers/youtube/YouTubeAccount.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringBuilder>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <limits>
#include <optional>

namespace {

using namespace chatterino;
using namespace Qt::Literals;

const QString API_BASE = u"https://youtube.googleapis.com/youtube/v3/"_s;

struct ApiRequest {
    NetworkRequestType type = NetworkRequestType::Get;
    /// Relative to API_BASE
    QString path;
    QUrlQuery query;
    std::optional<QJsonObject> body;
};

QString describeFailure(const NetworkResult &result)
{
    return YouTubeApi::formatError(result.getData(), result.formatError());
}

/// @param cb A function called with the request result
void execute(const ApiRequest &request, const QString &authToken,
             std::function<void(const NetworkResult &, bool ok)> cb)
{
    QUrl url(API_BASE % request.path);
    url.setQuery(request.query);

    auto req = NetworkRequest(url, request.type)
                   .header("Authorization", u"Bearer " % authToken)
                   .timeout(20'000)
                   .onSuccess([cb](const NetworkResult &result) {
                       cb(result, true);
                   })
                   .onError([cb](const NetworkResult &result) {
                       qCWarning(chatterinoYouTube)
                           << "API request failed:" << result.formatError();
                       cb(result, false);
                   });
    if (request.body)
    {
        std::move(req).json(*request.body).execute();
    }
    else
    {
        req.execute();
    }
}

/// Execute a request as `account`. If the token isn't accepted, this refreshes
/// the token and tries again once.
void executeAs(const std::shared_ptr<YouTubeAccount> &account,
               const ApiRequest &request, YouTubeApi::Callback<QJsonObject> cb,
               const QString &rejectedToken = {})
{
    account->withToken(
        [account, request, cb = std::move(cb),
         isRetry = !rejectedToken.isEmpty()](const ExpectedStr<QString> &res) {
            if (!res)
            {
                cb(makeUnexpected(res.error()));
                return;
            }
            const auto token = *res;
            execute(request, token,
                    [account, request, cb, isRetry, token](
                        const NetworkResult &result, bool ok) {
                        if (ok)
                        {
                            cb(result.parseJson());
                            return;
                        }
                        if (result.status() == 401 && !isRetry)
                        {
                            executeAs(account, request, cb, token);
                            return;
                        }
                        cb(makeUnexpected(describeFailure(result)));
                    });
        },
        rejectedToken);
}

}  // namespace

namespace chatterino {

const QString YouTubeApi::AUTHORIZE_URL =
    u"https://accounts.google.com/o/oauth2/v2/auth"_s;
const QString YouTubeApi::TOKEN_URL = u"https://oauth2.googleapis.com/token"_s;

void YouTubeApi::getOwnChannel(const QString &authToken,
                               Callback<YouTubeUser> cb)
{
    ApiRequest request{
        .type = NetworkRequestType::Get,
        .path = u"channels"_s,
        .query = {{u"part"_s, u"snippet"_s}, {u"mine"_s, u"true"_s}},
        .body = {},
    };
    execute(
        request, authToken,
        [cb = std::move(cb)](const NetworkResult &result, bool ok) {
            if (!ok)
            {
                cb(makeUnexpected(describeFailure(result)));
                return;
            }

            const auto channel =
                result.parseJson()["items"_L1].toArray().at(0).toObject();
            const auto snippet = channel["snippet"_L1].toObject();
            YouTubeUser user{
                .channelID = channel["id"_L1].toString(),
                .title = snippet["title"_L1].toString(),
                .handle = snippet["customUrl"_L1].toString(),
            };
            if (user.handle.startsWith('@'))
            {
                user.handle.removeFirst();
            }
            if (user.channelID.isEmpty() || user.title.isEmpty())
            {
                cb(makeUnexpected(
                    u"This Google account doesn't have a YouTube channel."_s));
                return;
            }
            cb(user);
        });
}

void YouTubeApi::getLiveChatID(const std::shared_ptr<YouTubeAccount> &account,
                               const QString &videoID, Callback<QString> cb)
{
    ApiRequest request{
        .type = NetworkRequestType::Get,
        .path = u"videos"_s,
        .query = {{u"part"_s, u"liveStreamingDetails"_s}, {u"id"_s, videoID}},
        .body = {},
    };
    executeAs(account, request,
              [cb = std::move(cb)](const ExpectedStr<QJsonObject> &res) {
                  if (!res)
                  {
                      cb(makeUnexpected(res.error()));
                      return;
                  }
                  const auto video =
                      res->value("items"_L1).toArray().at(0).toObject();
                  const auto id = video["liveStreamingDetails"_L1]
                                      .toObject()["activeLiveChatId"_L1]
                                      .toString();
                  if (id.isEmpty())
                  {
                      cb(makeUnexpected(u"This stream has no active chat."_s));
                      return;
                  }
                  cb(id);
              });
}

void YouTubeApi::sendMessage(const std::shared_ptr<YouTubeAccount> &account,
                             const QString &liveChatID, const QString &message,
                             Callback<void> cb)
{
    ApiRequest request{
        .type = NetworkRequestType::Post,
        .path = u"liveChat/messages"_s,
        .query = {{u"part"_s, u"snippet"_s}},
        .body =
            QJsonObject{
                {
                    "snippet"_L1,
                    QJsonObject{
                        {"liveChatId"_L1, liveChatID},
                        {"type"_L1, "textMessageEvent"_L1},
                        {
                            "textMessageDetails"_L1,
                            QJsonObject{{"messageText"_L1, message}},
                        },
                    },
                },
            },
    };
    executeAs(account, request,
              [cb = std::move(cb)](const ExpectedStr<QJsonObject> &res) {
                  if (!res)
                  {
                      cb(makeUnexpected(res.error()));
                      return;
                  }
                  cb({});
              });
}

QString YouTubeApi::formatError(const QByteArray &body, const QString &fallback)
{
    const auto error =
        QJsonDocument::fromJson(body).object()["error"_L1].toObject();
    const auto reason =
        error["errors"_L1].toArray().at(0).toObject()["reason"_L1].toString();

    const auto description = [&]() -> QString {
        if (reason == u"liveChatEnded")
        {
            return u"The live chat has ended."_s;
        }
        if (reason == u"liveChatDisabled")
        {
            return u"The live chat is disabled."_s;
        }
        if (reason == u"liveChatNotFound")
        {
            return u"The live chat was not found."_s;
        }
        if (reason == u"rateLimitExceeded" ||
            reason == u"userRateLimitExceeded")
        {
            return u"You are sending messages too quickly."_s;
        }
        if (reason == u"quotaExceeded" || reason == u"dailyLimitExceeded")
        {
            return u"The daily API quota of the Google Cloud project is used up."_s;
        }
        if (reason == u"forbidden" || reason == u"insufficientPermissions")
        {
            return u"You are not allowed to do this. The chat might be limited "
                   u"to members or subscribers, or you might be blocked."_s;
        }
        if (reason == u"accessNotConfigured")
        {
            return u"The YouTube Data API v3 is not enabled in the Google "
                   u"Cloud project."_s;
        }
        // This can contain markup
        auto message = error["message"_L1].toString();
        message.remove('<').remove('>');
        return message.isEmpty() ? fallback : message;
    }();

    if (reason.isEmpty())
    {
        return description;
    }
    return description % u" (" % reason % ')';
}

QString YouTubeApi::formatOAuthError(const NetworkResult &result)
{
    const auto json = result.parseJson();
    const auto error = json["error_description"_L1].toString(
        json["error"_L1].toString(u"no further information"_s));
    return u"Error: " % error % u" (" % result.formatError() % ')';
}

QByteArray YouTubeApi::encodeForm(
    const std::vector<std::pair<QString, QString>> &items)
{
    QByteArray encoded;
    for (const auto &[key, value] : items)
    {
        if (!encoded.isEmpty())
        {
            encoded += '&';
        }
        encoded += QUrl::toPercentEncoding(key);
        encoded += '=';
        encoded += QUrl::toPercentEncoding(value);
    }
    return encoded;
}

QDateTime YouTubeApi::expiryFromNow(const QJsonValue &expiresIn)
{
    const auto seconds = std::clamp<qint64>(expiresIn.toInteger(), 0,
                                            std::numeric_limits<qint32>::max());
    return QDateTime::currentDateTimeUtc().addSecs(seconds);
}

}  // namespace chatterino
