// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "common/Aliases.hpp"
#include "common/Atomic.hpp"
#include "common/Channel.hpp"
#include "common/ChannelChatters.hpp"
#include "messages/MessageBuilder.hpp"
#include "providers/youtube/YouTubeParser.hpp"

#include <pajlada/signals/signal.hpp>
#include <pajlada/signals/signalholder.hpp>
#include <QDateTime>
#include <QString>
#include <QTimer>

#include <chrono>
#include <deque>
#include <memory>
#include <unordered_set>
#include <vector>

namespace chatterino {

class EmoteMap;

struct Emote;
using EmotePtr = std::shared_ptr<const Emote>;

namespace youtube {

/// The time to wait after a request failed `nErrors` times in a row
std::chrono::milliseconds errorDelay(int nErrors);

/// The time to wait before looking for a stream again after the chat was lost
/// or couldn't be loaded `nFailures` times in a row
std::chrono::milliseconds chatRetryDelay(int nFailures);

}  // namespace youtube

/// A YouTube channel or a specific stream.
///
/// Chat is read from the endpoints used by the chat popout on youtube.com. This
/// doesn't need an account. The steps are:
///
/// 1. Load the channel's live page until there's a stream
///    (#checkLive(), repeats while offline)
/// 2. Load the chat popout (#connectChat())
/// 3. Poll for new messages (#poll(), repeats until the chat ends) and go back
///    to 1.
///
/// Only one of these steps is active at a time. `timer_` starts the next one.
class YouTubeChannel : public Channel, public ChannelChatters
{
public:
    YouTubeChannel(const youtube::ChannelInput &input);
    ~YouTubeChannel() override;

    void initialize();

    std::shared_ptr<YouTubeChannel> sharedFromThis();
    std::weak_ptr<YouTubeChannel> weakFromThis();

    const QString &getDisplayName() const override;
    const QString &getLocalizedName() const override;

    /// The ID of the channel (UC...). Empty if it's not known yet.
    const QString &channelID() const;

    /// The current stream if the channel is live and the channel otherwise.
    QString streamUrl() const;

    struct StreamData {
        bool isLive = false;
        QString videoID;
        QString title;
        QString thumbnailUrl;
        QString uptime;
        uint64_t viewerCount = 0;
        QDateTime startedAt;
    };
    const StreamData &streamData() const;
    pajlada::Signals::NoArgSignal streamDataChanged;
    pajlada::Signals::NoArgSignal liveStatusChanged;
    pajlada::Signals::NoArgSignal userStateChanged;

    bool isLive() const override;

    bool canSendMessage() const override;
    QString sendUnavailableReason() const override;
    void sendMessage(const QString &message) override;

    /// Replace the shortcodes of emojis (e.g. `:joy:`), but keep the shortcuts
    /// of custom emoji, because these are replaced by YouTube.
    QString replaceShortCodes(const QString &text) const;

    bool canReconnect() const override;
    void reconnect() override;

    bool isMod() const override;
    void setMod(bool mod);
    bool isBroadcaster() const override;

    /// Load the emotes for this channel from 7TV and BetterTTV.
    void reloadEmotes(bool manualRefresh);

    std::shared_ptr<const EmoteMap> seventvEmotes() const;
    EmotePtr seventvEmote(EmoteNameView name) const;
    std::shared_ptr<const EmoteMap> bttvEmotes() const;
    EmotePtr bttvEmote(EmoteNameView name) const;

    /// The custom emoji seen in chat.
    ///
    /// There's no way to list all emoji of a channel. The names are the
    /// shortcuts used to send the emoji (e.g. `:name:`).
    std::shared_ptr<const EmoteMap> youtubeEmotes() const;
    EmotePtr getOrAddEmoji(const youtube::Emoji &emoji);

    friend QDebug operator<<(QDebug dbg, const YouTubeChannel &chan);

protected:
    // The network code calls these with the parsed responses. Tests use these
    // too.
    void handleLivePage(const youtube::LivePage &page);
    void handleActions(const std::vector<youtube::Action> &actions,
                       bool isHistory);

private:
    enum class Step : uint8_t {
        CheckLive,
        ConnectChat,
        Poll,
    };
    void schedule(Step step, std::chrono::milliseconds delay);

    void checkLive();
    void connectChat();
    void poll();
    void loadMetadata();

    void handleChatPage(const youtube::ChatPage &page);
    void handlePollResponse(const youtube::PollResponse &response);
    void handleMetadata(const youtube::Metadata &metadata);

    /// Go back to checking if the channel is live. The delay increases every
    /// time this happens without getting messages in between.
    void disconnectChat(
        std::chrono::milliseconds minDelay = std::chrono::milliseconds{0});
    void setOffline();
    void setChatConnected(bool connected);
    /// Invoke #canSendChanged if the result of #canSendMessage() changed.
    void updateCanSend();
    void handleAccountChanged();
    void updateUptime();

    void setChannelInfo(const QString &channelID, const QString &title);

    enum class Status : uint8_t {
        None,
        Offline,
        Upcoming,
        NotFound,
        LoadFailed,
        ChatFailed,
        ChatUnavailable,
    };
    /// Add a system message unless it's the same status as before.
    void addStatusMessage(Status status, const QString &message);
    /// Add `text` followed by a link to the accounts page.
    void addLoginMessage(const QString &text);

    void addItem(const youtube::ChatItem &item,
                 std::vector<MessagePtr> *history);
    void deleteItem(const QString &messageID,
                    const std::vector<MessagePtr> *history);
    void deleteAuthor(const QString &authorID,
                      const std::vector<MessagePtr> *history);
    void addChatMessage(const MessagePtrMut &message,
                        const HighlightAlert &alert);

    /// Returns true if the ID wasn't seen before.
    bool rememberID(const QString &messageID);

    /// Send the first message from `pendingMessages_` unless there's already a
    /// request for sending messages.
    void sendNextMessage();

    void loadSeventvEmotes(bool manualRefresh);
    void loadBttvEmotes(bool manualRefresh);

    const youtube::ChannelInput input_;
    QString displayName_;
    QString channelID_;

    StreamData streamData_;
    bool isMod_ = false;

    QTimer timer_;
    Step nextStep_ = Step::CheckLive;
    QTimer metadataTimer_;
    /// Incremented to ignore responses for requests sent before reconnecting.
    uint32_t generation_ = 0;
    int failedRequests_ = 0;
    /// How often the chat was lost or failed to load since the last successful
    /// poll. Unlike `failedRequests_`, this isn't reset by the requests made
    /// for finding the stream and loading the chat.
    int chatFailures_ = 0;

    /// The status of the last message added by #addStatusMessage()
    Status lastStatus_ = Status::None;

    // State of the chat
    bool chatConnected_ = false;
    /// The last known result of #canSendMessage()
    bool couldSend_ = false;
    /// The last video we got messages from
    QString connectedVideoID_;
    /// The first response repeats the messages from the chat popout.
    bool nextPollIsHistory_ = false;
    QString apiKey_;
    QString clientVersion_;
    QString continuation_;
    std::chrono::milliseconds pollDelay_{0};

    std::unordered_set<QString> seenIDs_;
    /// Used to remove the oldest IDs from `seenIDs_`
    std::vector<QString> seenIDOrder_;
    size_t nextSeenID_ = 0;

    /// The ID used in the API to send messages for the video
    /// `liveChatVideoID_`
    QString liveChatID_;
    QString liveChatVideoID_;
    /// Messages are sent one by one to keep their order.
    std::deque<QString> pendingMessages_;
    bool isSending_ = false;

    /// The ID of the account `isMod_` is for
    QString accountID_;

    Atomic<std::shared_ptr<const EmoteMap>> seventvEmotes_;
    Atomic<std::shared_ptr<const EmoteMap>> bttvEmotes_;
    Atomic<std::shared_ptr<const EmoteMap>> youtubeEmotes_;

    pajlada::Signals::SignalHolder signalHolder_;
};

}  // namespace chatterino
