// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "controllers/accounts/Account.hpp"
#include "util/Expected.hpp"

#include <pajlada/signals/signal.hpp>
#include <QDateTime>
#include <QString>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace chatterino {

struct YouTubeAccountData {
    /// The ID of the user's channel (UC...)
    QString channelID;
    /// The name of the user's channel. This isn't unique.
    QString title;
    /// Without a leading '@'. Might be empty.
    QString handle;
    QString clientID;
    /// Might be empty
    QString clientSecret;
    QString authToken;
    QString refreshToken;
    QDateTime expiresAt;

    void save() const;
    static std::optional<YouTubeAccountData> loadRaw(const std::string &key);
};

class YouTubeAccount : public Account,
                       public std::enable_shared_from_this<YouTubeAccount>
{
public:
    YouTubeAccount(YouTubeAccountData data);
    ~YouTubeAccount() override;

    constexpr static std::chrono::minutes CHECK_REFRESH_INTERVAL{2};

    Q_DISABLE_COPY_MOVE(YouTubeAccount);

    /// Returns true if anything changed.
    bool update(const YouTubeAccountData &data);

    QString toString() const override;

    bool isAnonymous() const
    {
        return this->data_.channelID.isEmpty();
    }

    const QString &channelID() const
    {
        return this->data_.channelID;
    }
    const QString &title() const
    {
        return this->data_.title;
    }
    /// Without a leading '@'. Might be empty.
    const QString &handle() const
    {
        return this->data_.handle;
    }
    /// The name shown in chat (without a leading '@')
    const QString &username() const
    {
        return this->data_.handle.isEmpty() ? this->data_.title
                                            : this->data_.handle;
    }
    const QString &clientID() const
    {
        return this->data_.clientID;
    }
    const QString &clientSecret() const
    {
        return this->data_.clientSecret;
    }

    using TokenCallback = std::function<void(const ExpectedStr<QString> &)>;

    /// Get a valid access token.
    ///
    /// The token is refreshed first if it's about to expire or if it's still
    /// `rejectedToken` (i.e. one that just failed with 401).
    /// `cb` might be called immediately.
    void withToken(TokenCallback cb, const QString &rejectedToken = {});

    /// Refresh the token if it expires before the next check.
    void refreshIfNeeded();

    /// Make sure this account is never saved again.
    void markRemoved();

    /// Invoked once if Google doesn't accept the refresh token anymore. The
    /// user needs to log in again.
    pajlada::Signals::NoArgSignal loginRejected;

private:
    bool expiresIn(std::chrono::seconds duration) const;

    void doRefresh();
    void finishRefresh(const ExpectedStr<QString> &result);

    YouTubeAccountData data_;

    bool removed_ = false;
    /// Set if the refresh token was rejected
    bool loginExpired_ = false;
    bool refreshing_ = false;
    std::vector<TokenCallback> pendingCallbacks_;
};

}  // namespace chatterino
