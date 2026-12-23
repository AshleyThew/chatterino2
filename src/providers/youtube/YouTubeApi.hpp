// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "util/Expected.hpp"

#include <QByteArray>
#include <QDateTime>
#include <QJsonValue>
#include <QString>

#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace chatterino {

class NetworkResult;
class YouTubeAccount;

struct YouTubeUser {
    QString channelID;
    QString title;
    /// Without a leading '@'. Might be empty.
    QString handle;
};

/// The official YouTube Data API (v3).
///
/// This is only used for actions that need an account. Reading is done by
/// YouTubeChannel.
class YouTubeApi
{
public:
    template <typename T>
    using Callback = std::function<void(const ExpectedStr<T> &)>;

    static const QString AUTHORIZE_URL;
    static const QString TOKEN_URL;

    /// Messages must not have more characters than this.
    static constexpr qsizetype MAX_MESSAGE_LENGTH = 200;

    /// Get the channel that belongs to a token.
    static void getOwnChannel(const QString &authToken,
                              Callback<YouTubeUser> cb);

    /// Get the ID used to send messages in the chat of a video.
    static void getLiveChatID(const std::shared_ptr<YouTubeAccount> &account,
                              const QString &videoID, Callback<QString> cb);

    static void sendMessage(const std::shared_ptr<YouTubeAccount> &account,
                            const QString &liveChatID, const QString &message,
                            Callback<void> cb);

    /// Get a readable description of an error by the API.
    /// @param body The response
    /// @param fallback Used if the response doesn't describe the error
    static QString formatError(const QByteArray &body, const QString &fallback);

    /// Get a readable description of an error by one of the OAuth endpoints.
    static QString formatOAuthError(const NetworkResult &result);

    /// Encode a payload for `application/x-www-form-urlencoded`. Unlike
    /// QUrlQuery, this encodes all reserved characters.
    static QByteArray encodeForm(
        const std::vector<std::pair<QString, QString>> &items);

    /// Convert `expires_in` from an OAuth response
    static QDateTime expiryFromNow(const QJsonValue &expiresIn);
};

}  // namespace chatterino
