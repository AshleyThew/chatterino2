// SPDX-FileCopyrightText: 2023 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "controllers/completion/sources/UserSource.hpp"

#include "Application.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "controllers/completion/sources/Helpers.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "singletons/Settings.hpp"
#include "util/Helpers.hpp"
#include "util/MultiChannel.hpp"
#include "widgets/splits/InputCompletionItem.hpp"

#include <algorithm>
#include <unordered_set>
#include <utility>

namespace chatterino::completion {

UserSource::UserSource(const Channel *channel,
                       std::unique_ptr<UserStrategy> strategy,
                       ActionCallback callback, bool prependAt)
    : strategy_(std::move(strategy))
    , callback_(std::move(callback))
    , prependAt_(prependAt)
{
    this->initializeFromChannel(channel);
}

void UserSource::update(const QString &query)
{
    this->output_.clear();
    if (this->strategy_)
    {
        this->strategy_->apply(this->items_, this->output_, query);
    }
}

void UserSource::addToListModel(GenericListModel &model, size_t maxCount) const
{
    addVecToListModel(this->output_, model, maxCount,
                      [this](const UserItem &user) {
                          return std::make_unique<InputCompletionItem>(
                              nullptr, user.second, this->callback_);
                      });
}

void UserSource::addToStringList(QStringList &list, size_t maxCount,
                                 bool isFirstWord) const
{
    bool mentionComma = getSettings()->mentionUsersWithComma;
    addVecToStringList(this->output_, list, maxCount,
                       [this, isFirstWord, mentionComma](const UserItem &user) {
                           const auto userMention = formatUserMention(
                               user.second, isFirstWord, mentionComma);
                           QString strTemplate = this->prependAt_
                                                     ? QStringLiteral("@%1 ")
                                                     : QStringLiteral("%1 ");
                           return strTemplate.arg(userMention);
                       });
}

void UserSource::initializeFromChannel(const Channel *channel)
{
    if (const auto *mc = dynamic_cast<const MultiChannel *>(channel))
    {
        std::vector<UserItem> merged;
        std::unordered_set<QString> seen;
        for (const auto &child : mc->completionChannels())
        {
            this->items_.clear();
            this->initializeFromChannel(child.get());
            for (auto &item : this->items_)
            {
                if (seen.insert(item.first).second)
                {
                    merged.emplace_back(std::move(item));
                }
            }
        }
        this->items_ = std::move(merged);
        return;
    }

    if (channel->getType() == Channel::Type::TwitchWhispers)
    {
        const auto currentUser = getApp()->getAccounts()->twitch.getCurrent();
        this->items_.reserve(currentUser->whisperUsers().size());
        for (const auto &user : currentUser->whisperUsers())
        {
            this->items_.emplace_back(user, user);
        }
        return;
    }

    const auto *cc = dynamic_cast<const ChannelChatters *>(channel);
    if (!cc)
    {
        return;
    }

    this->items_ = cc->accessChatters()->all();

    // The names of YouTube channels can't be used to mention them
    if (getSettings()->alwaysIncludeBroadcasterInUserCompletions &&
        !channel->isYouTubeChannel())
    {
        auto it =
            std::ranges::find_if(this->items_, [channel](const UserItem &user) {
                return user.first == channel->getName();
            });

        if (it == this->items_.end())
        {
            this->items_.emplace_back(channel->getName(),
                                      channel->getDisplayName());
        }
    }
}

const std::vector<UserItem> &UserSource::output() const
{
    return this->output_;
}

}  // namespace chatterino::completion
