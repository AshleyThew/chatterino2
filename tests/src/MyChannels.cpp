// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "util/MyChannels.hpp"

#include "controllers/accounts/AccountController.hpp"
#include "providers/kick/KickAccount.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "providers/twitch/TwitchCommon.hpp"
#include "providers/youtube/YouTubeAccount.hpp"
#include "providers/youtube/YouTubeParser.hpp"
#include "Test.hpp"

#include <memory>

using namespace chatterino;
using namespace Qt::Literals;

namespace {

using Platform = MultiChannel::Platform;

const QString CHANNEL_ID = u"UCabcdefghijklmnopqrst_-"_s;
const QString OTHER_CHANNEL_ID = u"UCABCDEFGHIJKLMNOPQRST_-"_s;

void addTwitch(AccountController &accounts, const QString &name)
{
    accounts.twitch.accounts.insert(
        std::make_shared<TwitchAccount>(name, "", "", "id-" + name));
}

void addKick(AccountController &accounts, const QString &name, uint64_t id)
{
    accounts.kick.accounts.insert(std::make_shared<KickAccount>(
        KickAccountData{.username = name, .userID = id}));
}

void addYouTube(AccountController &accounts, const QString &id,
                const QString &title, const QString &handle)
{
    accounts.youtube.accounts.insert(
        std::make_shared<YouTubeAccount>(YouTubeAccountData{
            .channelID = id,
            .title = title,
            .handle = handle,
        }));
}

}  // namespace

TEST(MyChannels, loggedOut)
{
    AccountController accounts;
    ASSERT_TRUE(myChannels(accounts).empty());

    // anonymous accounts don't have a channel
    addTwitch(accounts, ANONYMOUS_USERNAME);
    addKick(accounts, "", 0);
    addYouTube(accounts, "", "", "");
    ASSERT_TRUE(myChannels(accounts).empty());
}

TEST(MyChannels, allAccounts)
{
    AccountController accounts;
    addYouTube(accounts, CHANNEL_ID, "My Channel", "Handle");
    addKick(accounts, "Kick_User", 1);
    addTwitch(accounts, "first");
    addTwitch(accounts, "second");

    const auto channels = myChannels(accounts);
    ASSERT_EQ(channels.size(), 4);

    ASSERT_EQ(channels[0].platform, Platform::Twitch);
    ASSERT_EQ(channels[0].name, "first");
    ASSERT_EQ(channels[0].label, "first");
    ASSERT_EQ(channels[1].platform, Platform::Twitch);
    ASSERT_EQ(channels[1].name, "second");

    ASSERT_EQ(channels[2].platform, Platform::Kick);
    ASSERT_EQ(channels[2].name, "kick_user");
    ASSERT_EQ(channels[2].label, "kick_user");

    ASSERT_EQ(channels[3].platform, Platform::YouTube);
    ASSERT_EQ(channels[3].name, CHANNEL_ID);
    ASSERT_EQ(channels[3].label, "My Channel");
    const auto parsed = youtube::parseChannelInput(channels[3].name);
    ASSERT_TRUE(parsed.has_value());
    ASSERT_EQ(parsed->kind, youtube::ChannelInput::Kind::ChannelID);
}

TEST(MyChannels, isSameChannel)
{
    AccountController accounts;
    // The title and the handle can be equal
    addYouTube(accounts, CHANNEL_ID, "handle", "handle");
    addYouTube(accounts, OTHER_CHANNEL_ID, "handle", "");
    const auto mine = myChannels(accounts);

    const auto youtube = [](const QString &name) {
        return MultiChannel::Spec{.platform = Platform::YouTube, .name = name};
    };
    const auto id = youtube(CHANNEL_ID);

    for (const auto *name :
         {"@handle", "Handle", "https://www.youtube.com/@Handle/live"})
    {
        ASSERT_TRUE(isSameChannel(mine, youtube(name), id)) << name;
        ASSERT_TRUE(isSameChannel(mine, id, youtube(name))) << name;
        // This isn't known without the account.
        ASSERT_FALSE(isSameChannel({}, youtube(name), id)) << name;
    }

    ASSERT_FALSE(isSameChannel(mine, youtube("@other"), id));
    ASSERT_FALSE(isSameChannel(mine, youtube(OTHER_CHANNEL_ID), id));
    ASSERT_FALSE(
        isSameChannel(mine, youtube(OTHER_CHANNEL_ID), youtube("@handle")));
    ASSERT_FALSE(isSameChannel(
        mine, {.platform = Platform::Twitch, .name = "handle"}, id));
}
