// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "util/MultiChannel.hpp"

#include "common/WindowDescriptors.hpp"
#include "controllers/commands/Command.hpp"
#include "controllers/commands/CommandController.hpp"
#include "mocks/BaseApplication.hpp"
#include "mocks/Channel.hpp"
#include "mocks/EmoteController.hpp"
#include "mocks/Logging.hpp"
#include "mocks/TwitchIrcServer.hpp"
#include "Test.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <map>
#include <memory>
#include <optional>
#include <vector>

using namespace chatterino;

namespace {

class TestChannel : public mock::MockChannel
{
public:
    using mock::MockChannel::MockChannel;

    bool canSendMessage() const override
    {
        return this->canSend;
    }

    void sendMessage(const QString &message) override
    {
        this->sent.append(message);
    }

    bool canSend = true;
    QStringList sent;
};

class TestTwitchServer : public mock::MockTwitchIrcServer
{
public:
    ChannelPtr getOrAddChannel(const QString &name) override
    {
        auto &channel = this->channels[name];
        if (!channel)
        {
            channel = std::make_shared<TestChannel>(name);
        }
        return channel;
    }

    std::map<QString, std::shared_ptr<TestChannel>> channels;
};

class MockApplication : public mock::BaseApplication
{
public:
    MockApplication()
        : commands(this->paths_)
    {
    }

    CommandController *getCommands() override
    {
        return &this->commands;
    }

    EmoteController *getEmotes() override
    {
        return &this->emotes;
    }

    ITwitchIrcServer *getTwitch() override
    {
        return &this->twitch;
    }

    ILogging *getChatLogger() override
    {
        return &this->logging;
    }

    CommandController commands;
    mock::EmoteController emotes;
    mock::EmptyLogging logging;
    TestTwitchServer twitch;
};

class MultiChannelTest : public ::testing::Test
{
protected:
    MultiChannelTest()
    {
        const std::vector<MultiChannel::Spec> specs{
            {.platform = MultiChannel::Platform::Twitch, .name = "a"},
            {.platform = MultiChannel::Platform::Twitch, .name = "b"},
            {.platform = MultiChannel::Platform::Twitch, .name = "c"},
        };
        this->multi = std::make_shared<MultiChannel>(
            specs, MultiChannelIndicatorMode::PlatformBadgeIfUnselected);
        this->a = this->app.twitch.channels["a"];
        this->b = this->app.twitch.channels["b"];
        this->c = this->app.twitch.channels["c"];
    }

    QStringList targets() const
    {
        QStringList names;
        for (const auto *target : this->multi->sendTargets())
        {
            names.append(target->channel->getName());
        }
        return names;
    }

    MockApplication app;
    std::shared_ptr<MultiChannel> multi;
    std::shared_ptr<TestChannel> a;
    std::shared_ptr<TestChannel> b;
    std::shared_ptr<TestChannel> c;
};

QJsonObject parse(const char *json)
{
    return QJsonDocument::fromJson(json).object();
}

}  // namespace

TEST_F(MultiChannelTest, SingleTarget)
{
    EXPECT_FALSE(this->multi->sendToAll());
    EXPECT_EQ(this->multi->sendTarget(), std::optional<size_t>{0});
    EXPECT_EQ(this->targets(), (QStringList{"a"}));

    this->multi->setActiveChannelIndex(1);
    EXPECT_EQ(this->targets(), (QStringList{"b"}));

    // The active channel is the target even if we can't send messages there
    this->b->canSend = false;
    EXPECT_EQ(this->targets(), (QStringList{"b"}));
    EXPECT_FALSE(this->multi->canSendMessage());

    this->b->canSend = true;
    this->multi->sendMessage("foo");
    EXPECT_TRUE(this->a->sent.isEmpty());
    EXPECT_EQ(this->b->sent, (QStringList{"foo"}));
    EXPECT_TRUE(this->c->sent.isEmpty());

    // The index is always valid
    this->multi->setActiveChannelIndex(42);
    EXPECT_EQ(this->targets(), (QStringList{"c"}));
}

TEST_F(MultiChannelTest, AllTargets)
{
    this->multi->setActiveChannelIndex(1);
    this->multi->setSendToAll(true);
    EXPECT_EQ(this->multi->sendTarget(), std::nullopt);
    EXPECT_EQ(this->multi->activeChannelIndex(), 1);
    EXPECT_EQ(this->targets(), (QStringList{"a", "b", "c"}));
    EXPECT_TRUE(this->multi->canSendMessage());

    this->b->canSend = false;
    EXPECT_EQ(this->targets(), (QStringList{"a", "c"}));
    EXPECT_TRUE(this->multi->canSendMessage());
    EXPECT_EQ(this->multi->completionChannels().size(), 2);

    this->multi->sendMessage("foo");
    EXPECT_EQ(this->a->sent, (QStringList{"foo"}));
    EXPECT_TRUE(this->b->sent.isEmpty());
    EXPECT_EQ(this->c->sent, (QStringList{"foo"}));

    this->a->canSend = false;
    this->c->canSend = false;
    EXPECT_TRUE(this->targets().isEmpty());
    EXPECT_FALSE(this->multi->canSendMessage());

    // Completions fall back to the active channel
    const auto completion = this->multi->completionChannels();
    ASSERT_EQ(completion.size(), 1);
    EXPECT_EQ(completion[0], this->b);
}

TEST_F(MultiChannelTest, CommandsAreOnlySentToActiveChannel)
{
    this->app.commands.items.append(Command{"!cmd", "test"});
    this->multi->setActiveChannelIndex(1);
    this->multi->setSendToAll(true);

    const QStringList commands{"/ban forsen", ".not-a-real-command", "!cmd"};
    for (const auto &command : commands)
    {
        this->multi->sendMessage(command);
    }
    EXPECT_TRUE(this->a->sent.isEmpty());
    EXPECT_EQ(this->b->sent, commands);
    EXPECT_TRUE(this->c->sent.isEmpty());

    // Regular messages are still sent to all channels
    this->multi->sendMessage("foo /ban forsen");
    EXPECT_EQ(this->a->sent, (QStringList{"foo /ban forsen"}));
    EXPECT_EQ(this->b->sent.size(), 4);
    EXPECT_EQ(this->c->sent, (QStringList{"foo /ban forsen"}));
}

TEST_F(MultiChannelTest, DuplicateChannels)
{
    const std::vector<MultiChannel::Spec> specs{
        {.platform = MultiChannel::Platform::Twitch, .name = "a"},
        {.platform = MultiChannel::Platform::Twitch, .name = "b"},
        {.platform = MultiChannel::Platform::Twitch, .name = "a"},
        {.platform = MultiChannel::Platform::Twitch, .name = "b"},
    };
    auto channel = std::make_shared<MultiChannel>(
        specs, MultiChannelIndicatorMode::PlatformBadgeIfUnselected);
    ASSERT_EQ(channel->channels().size(), 2);
    EXPECT_EQ(channel->channels()[0].channel, this->a);
    EXPECT_EQ(channel->channels()[1].channel, this->b);

    channel->setSendToAll(true);
    EXPECT_EQ(channel->sendTargets().size(), 2);
    channel->sendMessage("foo");
    EXPECT_EQ(this->a->sent, (QStringList{"foo"}));
    EXPECT_EQ(this->b->sent, (QStringList{"foo"}));

    // Messages must not be shown twice either
    this->a->addSystemMessage("bar");
    EXPECT_EQ(channel->countMessages(), 1);
}

TEST(MultiChannel, SpecIsSameChannel)
{
    using Platform = MultiChannel::Platform;
    using Spec = MultiChannel::Spec;

    const auto same = [](Platform platform, const QString &a,
                         const QString &b) {
        return Spec{.platform = platform, .name = a}.isSameChannel(
            Spec{.platform = platform, .name = b});
    };

    EXPECT_TRUE(same(Platform::Twitch, "forsen", " Forsen"));
    EXPECT_FALSE(same(Platform::Twitch, "forsen", "pajlada"));
    EXPECT_TRUE(same(Platform::Kick, "forsen", "FORSEN"));
    EXPECT_TRUE(same(Platform::YouTube, "@LofiGirl", "lofigirl"));
    EXPECT_TRUE(same(Platform::YouTube, "@LofiGirl",
                     "https://www.youtube.com/@lofigirl/live"));
    // Video IDs are case-sensitive
    EXPECT_TRUE(same(Platform::YouTube, "v=4xDzrJKXOOY",
                     "https://youtu.be/4xDzrJKXOOY"));
    EXPECT_FALSE(same(Platform::YouTube, "v=4xDzrJKXOOY", "v=4xdzrjkxooy"));

    EXPECT_FALSE(
        (Spec{.platform = Platform::Twitch, .name = "forsen"})
            .isSameChannel({.platform = Platform::Kick, .name = "forsen"}));
}

TEST_F(MultiChannelTest, TargetChangeSignal)
{
    int nChanges = 0;
    pajlada::Signals::ScopedConnection connection =
        this->multi->activeChannelChanged.connect([&] {
            nChanges++;
        });

    this->multi->setSendTarget(0);  // no change
    EXPECT_EQ(nChanges, 0);
    this->multi->setSendTarget(std::nullopt);
    EXPECT_EQ(nChanges, 1);
    this->multi->setSendTarget(std::nullopt);  // no change
    EXPECT_EQ(nChanges, 1);
    this->multi->setSendTarget(0);  // same index, but not all channels
    EXPECT_EQ(nChanges, 2);
    this->multi->setSendTarget(std::nullopt);
    EXPECT_EQ(nChanges, 3);
    this->multi->setSendTarget(2);  // index and mode are changed at once
    EXPECT_EQ(nChanges, 4);
    EXPECT_FALSE(this->multi->sendToAll());
    EXPECT_EQ(this->multi->activeChannelIndex(), 2);
}

TEST_F(MultiChannelTest, DescriptorFromChannel)
{
    this->multi->setActiveChannelIndex(2);
    this->multi->setSendToAll(true);

    SplitDescriptor descriptor;
    descriptor.setChannel(IndirectChannel{this->multi});
    EXPECT_EQ(descriptor.mcIndex, 2);
    EXPECT_TRUE(descriptor.mcSendToAll);

    auto channel = descriptor.decodeChannel().get();
    auto *decoded = dynamic_cast<MultiChannel *>(channel.get());
    ASSERT_NE(decoded, nullptr);
    EXPECT_EQ(decoded->channels().size(), 3);
    EXPECT_EQ(decoded->activeChannelIndex(), 2);
    EXPECT_TRUE(decoded->sendToAll());
}

TEST(MultiChannel, DescriptorRoundTrip)
{
    for (const bool sendToAll : {true, false})
    {
        SplitDescriptor descriptor;
        descriptor.type_ = "multi";
        descriptor.children = {
            {.platform = "Twitch", .channelName = "a"},
            {.platform = "Kick", .channelName = "b"},
        };
        descriptor.mcIndex = 1;
        descriptor.mcSendToAll = sendToAll;

        const auto json = descriptor.toJson();
        EXPECT_EQ(json["data"].toObject()["sendToAll"].toBool(!sendToAll),
                  sendToAll);

        const auto loaded = SplitDescriptor::loadFromJSON(json);
        EXPECT_EQ(loaded.children.size(), 2);
        EXPECT_EQ(loaded.mcIndex, 1);
        EXPECT_EQ(loaded.mcSendToAll, sendToAll);
    }
}

TEST(MultiChannel, DescriptorWithoutSendToAll)
{
    const auto descriptor = SplitDescriptor::loadFromJSON(parse(R"({
        "type": "split",
        "data": {
            "type": "multi",
            "name": "a,b",
            "children": [
                { "platform": "Twitch", "channel": "a" },
                { "platform": "Kick", "channel": "b" }
            ],
            "indicatorMode": "PlatformBadgeAlways",
            "activeIndex": 1
        }
    })"));
    EXPECT_EQ(descriptor.children.size(), 2);
    EXPECT_EQ(descriptor.mcIndicator,
              MultiChannelIndicatorMode::PlatformBadgeAlways);
    EXPECT_EQ(descriptor.mcIndex, 1);
    EXPECT_FALSE(descriptor.mcSendToAll);
}

TEST(MultiChannel, SendTargetCycle)
{
    using Target = std::optional<size_t>;

    // 0 -> 1 -> 2 -> all -> 0
    EXPECT_EQ(nextSendTarget(0, 3), Target{1});
    EXPECT_EQ(nextSendTarget(1, 3), Target{2});
    EXPECT_EQ(nextSendTarget(2, 3), std::nullopt);
    EXPECT_EQ(nextSendTarget(std::nullopt, 3), Target{0});

    EXPECT_EQ(previousSendTarget(0, 3), std::nullopt);
    EXPECT_EQ(previousSendTarget(std::nullopt, 3), Target{2});
    EXPECT_EQ(previousSendTarget(2, 3), Target{1});
    EXPECT_EQ(previousSendTarget(1, 3), Target{0});

    // "All" doesn't make sense for a single channel
    EXPECT_EQ(nextSendTarget(0, 1), Target{0});
    EXPECT_EQ(nextSendTarget(std::nullopt, 1), Target{0});
    EXPECT_EQ(previousSendTarget(0, 1), Target{0});
    EXPECT_EQ(previousSendTarget(std::nullopt, 1), Target{0});
}
