// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "common/SignalVector.hpp"

#include <pajlada/settings/setting.hpp>
#include <pajlada/signals/signal.hpp>
#include <pajlada/signals/signalholder.hpp>
#include <QString>
#include <QTimer>

#include <memory>

namespace chatterino {

class YouTubeAccount;
struct YouTubeAccountData;

class YouTubeAccountManager
{
public:
    YouTubeAccountManager();

    /// The current account. If the user isn't logged in, this is an anonymous
    /// account (never null).
    std::shared_ptr<YouTubeAccount> current() const;

    std::shared_ptr<YouTubeAccount> findUserByID(
        const QString &channelID) const;

    void reloadUsers();
    void load();

    bool isLoggedIn() const;

    /// The channel ID of the current account (titles aren't unique).
    pajlada::Settings::Setting<QString> currentID{"/youtubeAccounts/current",
                                                  ""};

    pajlada::Signals::NoArgSignal currentUserChanged;
    pajlada::Signals::NoArgSignal userListUpdated;
    /// Invoked once if the user needs to log in to the current account again.
    pajlada::Signals::NoArgSignal currentLoginExpired;

    SignalVector<std::shared_ptr<YouTubeAccount>> accounts;

private:
    void removeAccount(const YouTubeAccount &account);
    void refreshAccounts() const;

    std::shared_ptr<YouTubeAccount> currentUser_;
    std::shared_ptr<YouTubeAccount> anonymousUser_;
    QTimer refreshTimer_;
    pajlada::Signals::SignalHolder signalHolder_;
};

}  // namespace chatterino
