// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "messages/Message.hpp"
#include "messages/MessageBuilder.hpp"

#include <QColor>
#include <QDateTime>
#include <QString>

namespace chatterino {

class YouTubeChannel;

namespace youtube {
struct ChatItem;
}  // namespace youtube

class YouTubeMessageBuilder : public MessageBuilder
{
public:
    YouTubeMessageBuilder(SystemMessageTag, YouTubeChannel *channel,
                          const QDateTime &time);
    YouTubeMessageBuilder(YouTubeChannel *channel);

    struct Built {
        /// Describes an event like a Super Chat. Null for regular messages.
        MessagePtrMut event;
        /// What the user wrote. Null if there's no text.
        MessagePtrMut message;
        HighlightAlert alert;
    };
    static Built makeMessages(YouTubeChannel *channel,
                              const youtube::ChatItem &item);

    /// "A message from X was deleted: ..."
    static MessagePtrMut makeDeletionMessage(YouTubeChannel *channel,
                                             const Message &original);

    /// "All messages from X were removed."
    static MessagePtrMut makeAuthorRemovedMessage(YouTubeChannel *channel,
                                                  const Message &lastMessage);

    static MessagePtrMut makeLiveMessage(YouTubeChannel *channel,
                                         const QString &title);
    static MessagePtrMut makeOfflineMessage(YouTubeChannel *channel);

    /// YouTube doesn't have colored names. This is the color to use for a user.
    static QColor colorForUser(const QString &userID, bool isOwner,
                               bool isModerator);

    YouTubeChannel *channel() const
    {
        return this->channel_;
    }

private:
    void setAuthor(const youtube::ChatItem &item);

    void appendChannelName();
    void appendBadges(const youtube::ChatItem &item);
    void appendUsername();
    void appendMentionedUser(const QString &username, QString &text);
    /// Append the name of the channel as a link to the stream
    void appendStreamLink(MessageColor color);

    static MessagePtrMut makeEventMessage(YouTubeChannel *channel,
                                          const youtube::ChatItem &item);

    YouTubeChannel *channel_ = nullptr;
};

}  // namespace chatterino
