#pragma once

#include "common/Channel.hpp"
#include "util/MultiChannelIndicatorMode.hpp"

#include <pajlada/signals/scoped-connection.hpp>

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace chatterino {

struct ChildChannelDescriptor;

enum class MessagePlatform : uint8_t;

class MultiChannel : public Channel
{
public:
    enum class Platform : uint8_t {
        Twitch,
        Kick,
        YouTube,
    };

    struct Spec {
        Platform platform = Platform::Twitch;
        QString name;

        ChildChannelDescriptor descriptor() const;
        static std::optional<Spec> fromDescriptor(
            const ChildChannelDescriptor &descriptor);

        /// Returns true if this is known to be the same channel as `other`.
        ///
        /// Without loading them, we can't tell if a handle and an ID on YouTube
        /// are the same channel.
        bool isSameChannel(const Spec &other) const;

        friend QDataStream &operator<<(QDataStream &stream, const Spec &spec);
        friend QDataStream &operator>>(QDataStream &stream, Spec &spec);
    };

    /// Channels that appear multiple times are only added once.
    MultiChannel(std::span<const Spec> channels,
                 MultiChannelIndicatorMode indicatorMode);

    struct ChildChannel {
        Platform platform;
        ChannelPtr channel;
        std::vector<pajlada::Signals::ScopedConnection> connections;

        Spec spec() const;
        ChildChannelDescriptor descriptor() const;

        /// The name shown to the user (without the platform)
        QString displayName() const;
        /// #displayName() with the platform, e.g. "forsen (Twitch)"
        QString label() const;
    };

    std::span<const ChildChannel> channels() const;

    const QString &getDisplayName() const override;
    const QString &getLocalizedName() const override;

    /// Invoked when the active channel or #sendToAll() changes
    pajlada::Signals::NoArgSignal activeChannelChanged;
    const ChildChannel *activeChannel() const;
    size_t activeChannelIndex() const;
    void setActiveChannelIndex(size_t index);

    /// Returns true if messages are sent to all channels instead of only the
    /// active one.
    ///
    /// There's still an active channel in this mode. It's used for everything
    /// that needs exactly one channel (e.g. commands and moderation).
    bool sendToAll() const;
    void setSendToAll(bool sendToAll);

    /// Returns the index of the only channel messages are sent to or
    /// `std::nullopt` if they're sent to all channels.
    std::optional<size_t> sendTarget() const;
    /// Setter for #sendTarget(). `std::nullopt` selects all channels.
    void setSendTarget(std::optional<size_t> target);

    /// The channels the next message is sent to.
    ///
    /// If messages are sent to all channels, this excludes channels that can't
    /// send messages (so it might be empty). Otherwise, it's the active channel.
    /// Every channel is only included once.
    std::vector<const ChildChannel *> sendTargets() const;

    /// The channels to use for completing emotes and usernames.
    ///
    /// These are the #sendTargets() or the active channel if there are none.
    std::vector<ChannelPtr> completionChannels() const;

    bool isEmpty() const override;

    bool canSendMessage() const override;
    bool isWritable() const override;
    /// Send a message to all #sendTargets(). Commands are only sent to the
    /// active channel, because they can have side effects.
    void sendMessage(const QString &message) override;
    bool isMod() const override;
    bool isBroadcaster() const override;
    bool hasModRights() const override;
    bool hasHighRateLimit() const override;
    bool isLive() const override;
    bool isRerun() const override;
    bool shouldIgnoreHighlights() const override;
    bool canReconnect() const override;
    void reconnect() override;
    QString getCurrentStreamID() const override;

    MultiChannelIndicatorMode indicatorMode() const;

private:
    void refreshDisplayName();
    void setComputedName(const QString &name);

    QString uniqueName;
    QString computedName;
    std::vector<ChildChannel> channels_;
    size_t activeChannel_ = 0;
    bool sendToAll_ = false;

    MultiChannelIndicatorMode indicatorMode_ =
        MultiChannelIndicatorMode::PlatformBadgeIfUnselected;
};

bool platformMatches(MessagePlatform lhs, MultiChannel::Platform rhs) noexcept;

/// Returns the send target following @a current in a MultiChannel with
/// @a nChannels channels: 0 -> 1 -> ... -> all (`std::nullopt`) -> 0.
///
/// "All" is skipped if there's only one channel.
/// @sa MultiChannel::sendTarget()
std::optional<size_t> nextSendTarget(std::optional<size_t> current,
                                     size_t nChannels) noexcept;

/// The inverse of #nextSendTarget()
std::optional<size_t> previousSendTarget(std::optional<size_t> current,
                                         size_t nChannels) noexcept;

}  // namespace chatterino

Q_DECLARE_METATYPE(chatterino::MultiChannel::Platform)
Q_DECLARE_METATYPE(chatterino::MultiChannel::Spec)
