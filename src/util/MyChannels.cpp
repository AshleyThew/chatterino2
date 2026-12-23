// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "util/MyChannels.hpp"

#include "controllers/accounts/AccountController.hpp"
#include "providers/kick/KickAccount.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "providers/youtube/YouTubeAccount.hpp"

#include <algorithm>

namespace chatterino {

MultiChannel::Spec MyChannel::spec() const
{
    return {
        .platform = this->platform,
        .name = this->name,
    };
}

bool MyChannel::matches(const MultiChannel::Spec &spec) const
{
    if (this->spec().isSameChannel(spec))
    {
        return true;
    }
    return !this->alias.isEmpty() &&
           MultiChannel::Spec{.platform = this->platform, .name = this->alias}
               .isSameChannel(spec);
}

std::vector<MyChannel> myChannels(const AccountController &accounts)
{
    using Platform = MultiChannel::Platform;

    std::vector<MyChannel> channels;
    for (const auto &account : accounts.twitch.accounts.raw())
    {
        if (!account->isAnon())
        {
            channels.emplace_back(MyChannel{
                .platform = Platform::Twitch,
                .name = account->getUserName(),
                .label = account->getUserName(),
                .alias = {},
            });
        }
    }
    for (const auto &account : accounts.kick.accounts.raw())
    {
        if (!account->isAnonymous())
        {
            channels.emplace_back(MyChannel{
                .platform = Platform::Kick,
                .name = account->username(),
                .label = account->username(),
                .alias = {},
            });
        }
    }
    for (const auto &account : accounts.youtube.accounts.raw())
    {
        if (!account->isAnonymous())
        {
            channels.emplace_back(MyChannel{
                .platform = Platform::YouTube,
                .name = account->channelID(),
                .label = account->title().isEmpty() ? account->username()
                                                    : account->title(),
                .alias = account->handle().isEmpty() ? QString()
                                                     : '@' + account->handle(),
            });
        }
    }
    return channels;
}

bool isSameChannel(std::span<const MyChannel> mine,
                   const MultiChannel::Spec &lhs, const MultiChannel::Spec &rhs)
{
    return lhs.isSameChannel(rhs) ||
           std::ranges::any_of(mine, [&](const auto &channel) {
               return channel.matches(lhs) && channel.matches(rhs);
           });
}

}  // namespace chatterino
