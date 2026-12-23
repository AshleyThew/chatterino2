#include "util/MultiChannel.hpp"

#include "Application.hpp"
#include "common/WindowDescriptors.hpp"
#include "controllers/commands/CommandController.hpp"
#include "messages/Message.hpp"
#include "providers/kick/KickChatServer.hpp"
#include "providers/twitch/TwitchIrcServer.hpp"
#include "providers/youtube/YouTubeChatServer.hpp"
#include "providers/youtube/YouTubeParser.hpp"
#include "util/QCompareTransparent.hpp"
#include "util/QMagicEnum.hpp"

#include <QStringBuilder>
#include <QUuid>
#include <QVarLengthArray>

#include <algorithm>
#include <set>
#include <utility>

namespace {

using namespace chatterino;
using namespace Qt::Literals;

QString makeChannelName(const std::set<QString, QCompareCaseInsensitive> &known,
                        bool space)
{
    if (known.empty())
    {
        return u"Multichannel[empty]"_s;
    }

    bool first = true;
    QString combined;
    for (const auto &name : known)
    {
        if (first)
        {
            first = false;
        }
        else
        {
            combined += u',';
            if (space)
            {
                combined += u' ';
            }
        }
        combined += name;
    }
    return combined;
}

QString makeChannelName(std::span<const MultiChannel::Spec> specs, bool space)
{
    std::set<QString, QCompareCaseInsensitive> known;
    for (const auto &spec : specs)
    {
        known.emplace(spec.name);
    }
    return makeChannelName(known, space);
}

QString makeChannelName(std::span<const MultiChannel::ChildChannel> specs,
                        bool space)
{
    std::set<QString, QCompareCaseInsensitive> known;
    for (const auto &spec : specs)
    {
        // The names of YouTube channels might be IDs
        known.emplace(spec.platform == MultiChannel::Platform::YouTube
                          ? spec.displayName()
                          : spec.channel->getName());
    }
    return makeChannelName(known, space);
}

ChannelPtr resolveChannel(const MultiChannel::Spec &spec)
{
    switch (spec.platform)
    {
        case MultiChannel::Platform::Twitch:
            return getApp()->getTwitch()->getOrAddChannel(spec.name);
        case MultiChannel::Platform::Kick:
            return getApp()->getKickChatServer()->getOrCreate(spec.name);
        case MultiChannel::Platform::YouTube:
            return getApp()->getYouTubeChatServer()->getOrCreate(spec.name);
    }
    return Channel::getEmpty();
}

}  // namespace

namespace chatterino {

ChildChannelDescriptor MultiChannel::Spec::descriptor() const
{
    return ChildChannelDescriptor{
        .platform = qmagicenum::enumNameString(this->platform),
        .channelName = this->name,
    };
}

std::optional<MultiChannel::Spec> MultiChannel::Spec::fromDescriptor(
    const ChildChannelDescriptor &descriptor)
{
    auto platform = qmagicenum::enumCast<Platform>(descriptor.platform);
    if (!platform)
    {
        return std::nullopt;
    }
    return MultiChannel::Spec{
        .platform = *platform,
        .name = descriptor.channelName,
    };
}

bool MultiChannel::Spec::isSameChannel(const Spec &other) const
{
    if (this->platform != other.platform)
    {
        return false;
    }
    if (this->platform == Platform::YouTube)
    {
        const auto lhs = youtube::parseChannelInput(this->name);
        const auto rhs = youtube::parseChannelInput(other.name);
        if (lhs || rhs)
        {
            return lhs == rhs;
        }
    }
    return this->name.trimmed().compare(other.name.trimmed(),
                                        Qt::CaseInsensitive) == 0;
}

QDataStream &operator<<(QDataStream &stream, const MultiChannel::Spec &spec)
{
    stream << spec.platform;
    stream << spec.name;
    return stream;
}

QDataStream &operator>>(QDataStream &stream, MultiChannel::Spec &spec)
{
    stream >> spec.platform;
    stream >> spec.name;
    return stream;
}

MultiChannel::Spec MultiChannel::ChildChannel::spec() const
{
    return {
        .platform = this->platform,
        .name = this->channel->getName(),
    };
}

ChildChannelDescriptor MultiChannel::ChildChannel::descriptor() const
{
    return this->spec().descriptor();
}

QString MultiChannel::ChildChannel::displayName() const
{
    const auto &name = this->channel->getDisplayName();
    return name.isEmpty() ? this->channel->getName() : name;
}

QString MultiChannel::ChildChannel::label() const
{
    return this->displayName() % u" (" %
           qmagicenum::enumNameString(this->platform) % u')';
}

MultiChannel::MultiChannel(std::span<const Spec> channels,
                           MultiChannelIndicatorMode indicatorMode)
    : Channel(makeChannelName(channels, false), Type::Multi)
    , indicatorMode_(indicatorMode)
{
    for (const auto &spec : channels)
    {
        auto channel = resolveChannel(spec);
        if (std::ranges::any_of(this->channels_, [&](const auto &child) {
                return child.channel == channel;
            }))
        {
            continue;
        }

        std::vector<pajlada::Signals::ScopedConnection> connections;
        connections.emplace_back(channel->messageAppended.connect(
            [this](const auto &ptr, auto flags) {
                this->addMessage(ptr, MessageContext::Repost, flags);
            }));
        connections.emplace_back(
            channel->messagesAddedAtStart.connect([this](const auto &msgs) {
                if (this->hasMessages())
                {
                    this->fillInMissingMessages(msgs);
                }
                else
                {
                    this->addMessagesAtStart(msgs);
                }
            }));
        connections.emplace_back(channel->messageReplaced.connect(
            [this](size_t idx, const MessagePtr &prev,
                   const MessagePtr &replaced) {
                this->replaceMessage(idx, prev, replaced);
            }));
        connections.emplace_back(
            channel->filledInMessages.connect([this](const auto &msgs) {
                this->fillInMissingMessages(msgs);
            }));
        connections.emplace_back(channel->displayNameChanged.connect([this] {
            this->refreshDisplayName();
        }));
        // Ignore messagesCleared - we'd need to figure out which messages to clear.

        this->channels_.emplace_back(ChildChannel{
            .platform = spec.platform,
            .channel = std::move(channel),
            .connections = std::move(connections),
        });
    }
    this->refreshDisplayName();

    QVarLengthArray<std::vector<MessagePtr>, 4> snapshots;
    QVarLengthArray<std::span<const MessagePtr>, 4> snapshotViews;
    for (const auto &chan : this->channels_)
    {
        snapshotViews.emplace_back(
            snapshots.emplace_back(chan.channel->getMessageSnapshot()));
    }
    this->mergeFrom(snapshotViews);
}

const QString &MultiChannel::getDisplayName() const
{
    return this->computedName;
}

const QString &MultiChannel::getLocalizedName() const
{
    return this->computedName;
}

std::span<const MultiChannel::ChildChannel> MultiChannel::channels() const
{
    return this->channels_;
}

const MultiChannel::ChildChannel *MultiChannel::activeChannel() const
{
    if (this->activeChannel_ >= this->channels_.size())
    {
        return nullptr;
    }
    return &this->channels_[this->activeChannel_];
}

size_t MultiChannel::activeChannelIndex() const
{
    return this->activeChannel_;
}

void MultiChannel::setActiveChannelIndex(size_t index)
{
    index = this->channels_.empty()
                ? 0
                : std::min<size_t>(index, this->channels_.size() - 1);
    if (this->activeChannel_ == index)
    {
        return;
    }
    this->activeChannel_ = index;
    this->activeChannelChanged.invoke();
}

bool MultiChannel::sendToAll() const
{
    return this->sendToAll_;
}

void MultiChannel::setSendToAll(bool sendToAll)
{
    if (this->sendToAll_ == sendToAll)
    {
        return;
    }
    this->sendToAll_ = sendToAll;
    this->activeChannelChanged.invoke();
}

std::optional<size_t> MultiChannel::sendTarget() const
{
    if (this->sendToAll_)
    {
        return std::nullopt;
    }
    return this->activeChannel_;
}

void MultiChannel::setSendTarget(std::optional<size_t> target)
{
    if (!target)
    {
        this->setSendToAll(true);
        return;
    }

    // Make sure we only signal once with both values updated
    const bool wasSendToAll = std::exchange(this->sendToAll_, false);
    const auto prevIndex = this->activeChannel_;
    this->setActiveChannelIndex(*target);
    if (wasSendToAll && prevIndex == this->activeChannel_)
    {
        this->activeChannelChanged.invoke();
    }
}

std::vector<const MultiChannel::ChildChannel *> MultiChannel::sendTargets()
    const
{
    std::vector<const ChildChannel *> targets;
    if (!this->sendToAll_)
    {
        if (const auto *active = this->activeChannel())
        {
            targets.emplace_back(active);
        }
        return targets;
    }

    for (const auto &child : this->channels_)
    {
        const bool isKnown =
            std::ranges::any_of(targets, [&](const auto *target) {
                return target->channel == child.channel;
            });
        if (!isKnown && child.channel->canSendMessage())
        {
            targets.emplace_back(&child);
        }
    }
    return targets;
}

std::vector<ChannelPtr> MultiChannel::completionChannels() const
{
    std::vector<ChannelPtr> channels;
    for (const auto *target : this->sendTargets())
    {
        channels.emplace_back(target->channel);
    }
    if (channels.empty())
    {
        if (const auto *active = this->activeChannel())
        {
            channels.emplace_back(active->channel);
        }
    }
    return channels;
}

bool MultiChannel::isEmpty() const
{
    return false;
}

bool MultiChannel::canSendMessage() const
{
    if (this->sendToAll_)
    {
        return std::ranges::any_of(this->channels_, [](const auto &c) {
            return c.channel->canSendMessage();
        });
    }

    const auto *active = this->activeChannel();
    if (active)
    {
        return active->channel->canSendMessage();
    }
    return false;
}

bool MultiChannel::isWritable() const
{
    if (this->sendToAll_)
    {
        return std::ranges::any_of(this->channels_, [](const auto &c) {
            return c.channel->isWritable();
        });
    }

    const auto *active = this->activeChannel();
    if (active)
    {
        return active->channel->isWritable();
    }
    return false;
}

void MultiChannel::sendMessage(const QString &message)
{
    const auto *active = this->activeChannel();
    if (this->sendToAll_ && active &&
        getApp()->getCommands()->isCommand(message))
    {
        active->channel->sendMessage(message);
        return;
    }

    for (const auto *target : this->sendTargets())
    {
        target->channel->sendMessage(message);
    }
}

bool MultiChannel::isMod() const
{
    const auto *active = this->activeChannel();
    if (active)
    {
        return active->channel->isMod();
    }
    return false;
}

bool MultiChannel::isBroadcaster() const
{
    const auto *active = this->activeChannel();
    if (active)
    {
        return active->channel->isBroadcaster();
    }
    return false;
}

bool MultiChannel::hasModRights() const
{
    const auto *active = this->activeChannel();
    if (active)
    {
        return active->channel->hasModRights();
    }
    return false;
}

bool MultiChannel::hasHighRateLimit() const
{
    const auto *active = this->activeChannel();
    if (active)
    {
        return active->channel->hasHighRateLimit();
    }
    return false;
}

bool MultiChannel::isLive() const
{
    return std::ranges::any_of(this->channels_, [](const auto &c) {
        return c.channel->isLive();
    });
}

bool MultiChannel::isRerun() const
{
    return std::ranges::any_of(this->channels_, [](const auto &c) {
        return c.channel->isRerun();
    });
}

bool MultiChannel::shouldIgnoreHighlights() const
{
    const auto *active = this->activeChannel();
    if (active)
    {
        return active->channel->shouldIgnoreHighlights();
    }
    return false;
}

bool MultiChannel::canReconnect() const
{
    return true;
}

void MultiChannel::reconnect()
{
    for (const auto &chan : this->channels_)
    {
        chan.channel->reconnect();
    }
}

QString MultiChannel::getCurrentStreamID() const
{
    const auto *active = this->activeChannel();
    if (active)
    {
        return active->channel->getCurrentStreamID();
    }
    return {};
}

MultiChannelIndicatorMode MultiChannel::indicatorMode() const
{
    return this->indicatorMode_;
}

void MultiChannel::refreshDisplayName()
{
    if (this->channels_.empty())
    {
        this->setComputedName(u"empty"_s);
        return;
    }
    this->setComputedName(makeChannelName(this->channels_, true));
}

void MultiChannel::setComputedName(const QString &name)
{
    if (this->computedName == name)
    {
        return;
    }
    this->computedName = name;
    this->displayNameChanged.invoke();
}

std::optional<size_t> nextSendTarget(std::optional<size_t> current,
                                     size_t nChannels) noexcept
{
    if (!current || nChannels < 2)
    {
        return size_t{0};
    }
    if (*current + 1 >= nChannels)
    {
        return std::nullopt;
    }
    return *current + 1;
}

std::optional<size_t> previousSendTarget(std::optional<size_t> current,
                                         size_t nChannels) noexcept
{
    if (nChannels < 2)
    {
        return size_t{0};
    }
    if (!current)
    {
        return nChannels - 1;
    }
    if (*current == 0)
    {
        return std::nullopt;
    }
    return *current - 1;
}

bool platformMatches(MessagePlatform lhs, MultiChannel::Platform rhs) noexcept
{
    switch (lhs)
    {
        case MessagePlatform::AnyOrTwitch:
            return rhs == MultiChannel::Platform::Twitch;
        case MessagePlatform::Kick:
            return rhs == MultiChannel::Platform::Kick;
        case MessagePlatform::YouTube:
            return rhs == MultiChannel::Platform::YouTube;
    }
    return false;
}

}  // namespace chatterino
