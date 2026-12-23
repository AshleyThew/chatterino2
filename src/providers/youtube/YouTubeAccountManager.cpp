// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/youtube/YouTubeAccountManager.hpp"

#include "common/QLogging.hpp"
#include "providers/youtube/YouTubeAccount.hpp"
#include "util/RapidJsonSerializeQString.hpp"  // IWYU pragma: keep
#include "util/SharedPtrElementLess.hpp"

#include <pajlada/settings/setting.hpp>

namespace chatterino {

YouTubeAccountManager::YouTubeAccountManager()
    : accounts(SharedPtrElementLess<YouTubeAccount>{})
    , anonymousUser_(std::make_shared<YouTubeAccount>(YouTubeAccountData{}))
{
    std::ignore = this->accounts.itemRemoved.connect([this](const auto &acc) {
        // There might still be a request to refresh the token.
        acc.item->markRemoved();
        this->removeAccount(*acc.item);
    });

    this->refreshTimer_.setSingleShot(false);
    this->refreshTimer_.setInterval(YouTubeAccount::CHECK_REFRESH_INTERVAL);
    // NOLINTNEXTLINE(clazy-connect-3arg-lambda)
    QObject::connect(&this->refreshTimer_, &QTimer::timeout, [this] {
        this->refreshAccounts();
    });
}

std::shared_ptr<YouTubeAccount> YouTubeAccountManager::current() const
{
    if (!this->currentUser_)
    {
        return this->anonymousUser_;
    }
    return this->currentUser_;
}

std::shared_ptr<YouTubeAccount> YouTubeAccountManager::findUserByID(
    const QString &channelID) const
{
    for (const auto &acc : this->accounts.raw())
    {
        if (acc->channelID() == channelID)
        {
            return acc;
        }
    }
    return nullptr;
}

bool YouTubeAccountManager::isLoggedIn() const
{
    return !this->current()->isAnonymous();
}

void YouTubeAccountManager::reloadUsers()
{
    auto keys =
        pajlada::Settings::SettingManager::getObjectKeys("/youtubeAccounts");

    bool listUpdated = false;
    for (const auto &key : keys)
    {
        if (key == "current")
        {
            continue;
        }

        auto data = YouTubeAccountData::loadRaw(key);
        if (!data)
        {
            continue;
        }

        if (auto existing = this->findUserByID(data->channelID))
        {
            if (existing->update(*data) && existing == this->current())
            {
                this->currentUserChanged.invoke();
            }
            continue;
        }

        qCDebug(chatterinoYouTube) << "Added account" << data->channelID;
        auto account = std::make_shared<YouTubeAccount>(std::move(*data));
        this->signalHolder_.managedConnect(
            account->loginRejected, [this, id = account->channelID()] {
                if (this->current()->channelID() == id)
                {
                    this->currentLoginExpired.invoke();
                }
            });
        this->accounts.insert(account);
        listUpdated = true;
    }

    if (listUpdated)
    {
        this->userListUpdated.invoke();
        this->refreshAccounts();
    }
}

void YouTubeAccountManager::load()
{
    this->reloadUsers();
    this->refreshTimer_.start();

    this->currentID.connect([this](const QString &channelID) {
        // This is null (anonymous) if there's no such user.
        this->currentUser_ = this->findUserByID(channelID);
        qCDebug(chatterinoYouTube)
            << "Current user updated to"
            << (this->currentUser_ ? channelID : QStringLiteral("anonymous"));

        this->currentUserChanged.invoke();
    });
}

void YouTubeAccountManager::removeAccount(const YouTubeAccount &account)
{
    pajlada::Settings::SettingManager::gRemoveSetting(
        "/youtubeAccounts/uid" + account.channelID().toStdString());

    if (account.channelID() == this->currentID.getValue())
    {
        this->currentID = "";
    }

    this->userListUpdated.invoke();
}

void YouTubeAccountManager::refreshAccounts() const
{
    for (const auto &acc : this->accounts.raw())
    {
        acc->refreshIfNeeded();
    }
}

}  // namespace chatterino
