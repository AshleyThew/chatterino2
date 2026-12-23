// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/youtube/YouTubeMessageBuilder.hpp"

#include "Application.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "controllers/emotes/EmoteController.hpp"
#include "controllers/highlights/HighlightController.hpp"
#include "controllers/highlights/HighlightResult.hpp"
#include "messages/Emote.hpp"
#include "messages/MessageElement.hpp"
#include "providers/bttv/BttvEmotes.hpp"
#include "providers/colors/ColorProvider.hpp"
#include "providers/emoji/Emojis.hpp"
#include "providers/ffz/FfzEmotes.hpp"
#include "providers/seventv/SeventvEmotes.hpp"
#include "providers/twitch/TwitchBadge.hpp"  // IWYU pragma: keep
#include "providers/youtube/YouTubeAccount.hpp"
#include "providers/youtube/YouTubeBadges.hpp"
#include "providers/youtube/YouTubeChannel.hpp"
#include "providers/youtube/YouTubeParser.hpp"
#include "singletons/Settings.hpp"
#include "util/Helpers.hpp"
#include "util/Variant.hpp"

#include <QRegularExpression>
#include <QStringBuilder>

#include <variant>

namespace {

using namespace chatterino;
using namespace Qt::Literals;

/// These are the colors YouTube uses for the names of these users.
constexpr QColor OWNER_COLOR{255, 214, 0};
constexpr QColor MODERATOR_COLOR{94, 132, 241};

EmotePtr lookupEmote(const YouTubeChannel &channel, QStringView word)
{
    const EmoteNameView name{word};

    if (auto emote = channel.seventvEmote(name))
    {
        return emote;
    }
    if (auto emote = channel.bttvEmote(name))
    {
        return emote;
    }
    if (auto emote = getApp()->getFfzEmotes()->emote(name))
    {
        return *emote;
    }
    if (auto emote = getApp()->getBttvEmotes()->emote(name))
    {
        return *emote;
    }
    if (auto emote = getApp()->getSeventvEmotes()->globalEmote(name))
    {
        return *emote;
    }
    return nullptr;
}

/// Try to append a mention like "@user-name,"
///
/// Handles can contain more characters than the names on Twitch, so this can't
/// be done by MessageBuilder.
bool tryAppendMention(YouTubeMessageBuilder &builder, QStringView word)
{
    static const QRegularExpression mentionRegex(
        u"^@([\\w.\u00b7-]*\\w)([.,!?;:]*)$"_s,
        QRegularExpression::UseUnicodePropertiesOption);

    if (!word.startsWith('@'))
    {
        return false;
    }
    const auto match = mentionRegex.matchView(word);
    if (!match.hasMatch())
    {
        return false;
    }

    const auto username = match.captured(1);
    const auto punctuation = match.captured(2);
    const auto textColor = builder.textColor();
    builder
        .emplace<MentionElement>(QString('@' % username), username, textColor,
                                 builder.channel()->getUserColor(username))
        ->setTrailingSpace(punctuation.isEmpty())
        ->addFlags(MessageElementFlag::YouTubeUsername);
    if (!punctuation.isEmpty())
    {
        builder.emplace<TextElement>(punctuation, MessageElementFlag::Text,
                                     textColor);
    }
    return true;
}

void appendWord(YouTubeMessageBuilder &builder, QStringView word)
{
    if (auto emote = lookupEmote(*builder.channel(), word))
    {
        builder.appendEmote(emote);
        return;
    }
    if (tryAppendMention(builder, word))
    {
        return;
    }
    builder.addWordFromUserMessage(word, builder.channel());
}

void appendText(YouTubeMessageBuilder &builder, const QString &text)
{
    const auto simplified = text.simplified();
    for (auto word : QStringView(simplified).tokenize(u' ', Qt::SkipEmptyParts))
    {
        for (const auto &variant :
             getApp()->getEmotes()->getEmojis()->parse(word))
        {
            std::visit(variant::Overloaded{
                           [&](const EmotePtr &emote) {
                               builder.emplace<EmoteElement>(
                                   emote, MessageElementFlag::EmojiAll);
                           },
                           [&](QStringView text) {
                               appendWord(builder, text);
                           },
                       },
                       variant);
        }
    }
}

/// Append the content of a message
/// @returns The text of the message
QString appendRuns(YouTubeMessageBuilder &builder,
                   const youtube::ChatItem &item)
{
    for (const auto &run : item.runs)
    {
        if (run.emoji && run.emoji->isCustom)
        {
            builder.emplace<EmoteElement>(
                builder.channel()->getOrAddEmoji(*run.emoji),
                MessageElementFlag::Emote, builder.textColor());
        }
        else if (!run.url.isEmpty())
        {
            // The text of a link is shortened.
            builder.addWordFromUserMessage(run.url);
        }
        else
        {
            appendText(builder, run.text);
        }
    }
    return item.text().simplified();
}

QString displayedUsername(const Message &message)
{
    QString usernameText = getSettings()->usernameDisplayMode.getValue() ==
                                   UsernameDisplayMode::Username
                               ? message.loginName
                               : message.displayName;

    if (auto nicknameText = getSettings()->matchNickname(usernameText))
    {
        return *nicknameText;
    }
    return usernameText;
}

HighlightAlert processHighlights(YouTubeMessageBuilder &builder,
                                 const MessageParseArgs &args)
{
    if (getSettings()->isBlacklistedUser(builder->loginName))
    {
        // Do nothing. We ignore highlights from this user.
        return {};
    }

    const auto currentUser = getApp()->getAccounts()->youtube.current();
    const bool self = !currentUser->isAnonymous() &&
                      builder->userID == currentUser->channelID();
    auto [highlighted, highlightResult] = getApp()->getHighlights()->check({
        .args = args,
        .twitchBadges = {},
        .senderName = builder->loginName,
        .originalMessage = builder->messageText,
        .messageFlags = builder->flags,
        .self = self,
        .runContext =
            filters::RunContext{
                .message = builder.message(),
                .channel = builder.channel(),
            },
        .platform = builder->platform,
    });

    if (!highlighted)
    {
        return {};
    }

    // This message triggered one or more highlights, act upon the highlight result
    builder->flags.set(MessageFlag::Highlighted);
    builder->highlightColor = highlightResult.color;
    if (highlightResult.showInMentions)
    {
        builder->flags.set(MessageFlag::ShowInMentions);
    }

    return {
        .sound = highlightResult.sound,
        .windowAlert = highlightResult.alert,
    };
}

QString describeEvent(const youtube::ChatItem &item)
{
    using Kind = youtube::ChatItem::Kind;

    switch (item.kind)
    {
        case Kind::Paid:
            return u"sent a Super Chat for " % item.amount % '.';
        case Kind::Sticker:
            if (item.header.isEmpty())
            {
                return u"sent a Super Sticker for " % item.amount % '.';
            }
            return u"sent a Super Sticker for " % item.amount % u": " %
                   item.header;
        case Kind::Membership:
            if (item.header.isEmpty())
            {
                return u"is now a member."_s;
            }
            return u"is a member: " % item.header;
        case Kind::MembershipGift:
            if (item.header.isEmpty())
            {
                return u"gifted memberships."_s;
            }
            // "Gifted 5 X memberships"
            return item.header.at(0).toLower() % item.header.sliced(1) % '.';
        case Kind::MembershipRedemption:
            // "was gifted a membership by X"
            return item.header;
        case Kind::Gift:
            // "sent 100"
            return item.header % u" (gift)";
        case Kind::Text:
        case Kind::Notice:
            break;
    }
    return {};
}

}  // namespace

namespace chatterino {

YouTubeMessageBuilder::YouTubeMessageBuilder(SystemMessageTag /* tag */,
                                             YouTubeChannel *channel,
                                             const QDateTime &time)
    : channel_(channel)
{
    this->appendChannelName();
    this->emplace<TimestampElement>(time.time());
    this->message().flags.set(MessageFlag::System);
    this->message().platform = MessagePlatform::YouTube;
    this->message().channelName = channel->getName();
    this->message().timestamp = time;
}

YouTubeMessageBuilder::YouTubeMessageBuilder(YouTubeChannel *channel)
    : channel_(channel)
{
    this->message().platform = MessagePlatform::YouTube;
    this->message().channelName = channel->getName();
}

YouTubeMessageBuilder::Built YouTubeMessageBuilder::makeMessages(
    YouTubeChannel *channel, const youtube::ChatItem &item)
{
    using Kind = youtube::ChatItem::Kind;

    const auto timestamp = item.timestamp.isValid()
                               ? item.timestamp
                               : QDateTime::currentDateTime();

    if (item.kind == Kind::Notice)
    {
        YouTubeMessageBuilder builder(systemMessage, channel, timestamp);
        builder->id = item.id;
        builder->flags.set(MessageFlag::DoNotTriggerNotification);
        const auto text = item.text().simplified();
        builder.emplace<TextElement>(text, MessageElementFlag::Text,
                                     MessageColor::System);
        builder->messageText = text;
        builder->searchText = text;
        return {.event = builder.release(), .message = {}, .alert = {}};
    }

    Built built;
    if (item.kind != Kind::Text)
    {
        built.event = makeEventMessage(channel, item);
        if (item.runs.empty())
        {
            built.event->id = item.id;
            return built;
        }
    }

    YouTubeMessageBuilder builder(channel);
    builder->id = item.id;
    builder->timestamp = timestamp;
    builder.setAuthor(item);

    builder.appendChannelName();
    builder.emplace<TimestampElement>(timestamp.time());
    builder.appendBadges(item);
    builder.appendUsername();
    channel->addRecentChatter(builder->displayName);

    builder->messageText = appendRuns(builder, item);
    builder->searchText = builder->loginName % ' ' % builder->displayName %
                          u": " % builder->messageText;

    MessageParseArgs args;
    if (built.event)
    {
        builder->flags.set(MessageFlag::Subscription);
        args.isSubscriptionMessage = true;
    }
    built.alert = processHighlights(builder, args);
    built.message = builder.release();
    return built;
}

MessagePtrMut YouTubeMessageBuilder::makeEventMessage(
    YouTubeChannel *channel, const youtube::ChatItem &item)
{
    YouTubeMessageBuilder builder(systemMessage, channel,
                                  item.timestamp.isValid()
                                      ? item.timestamp
                                      : QDateTime::currentDateTime());
    // This uses the highlight color for subscriptions.
    builder->flags.set(MessageFlag::Subscription);
    builder.setAuthor(item);

    QString text;
    builder.appendMentionedUser(item.authorName, text);
    const auto description = describeEvent(item);
    builder.emplace<TextElement>(description, MessageElementFlag::Text,
                                 MessageColor::System);
    text += description;

    builder->messageText = text;
    builder->searchText = text;
    return builder.release();
}

MessagePtrMut YouTubeMessageBuilder::makeDeletionMessage(
    YouTubeChannel *channel, const Message &original)
{
    YouTubeMessageBuilder builder(systemMessage, channel,
                                  QDateTime::currentDateTime());
    builder->flags.set(MessageFlag::DoNotTriggerNotification,
                       MessageFlag::ModerationAction);
    builder->loginName = original.loginName;
    builder->userID = original.userID;

    QString text;
    builder.emplaceSystemTextAndUpdate(u"A message from"_s, text);
    builder.appendMentionedUser(original.displayName, text);
    builder.emplaceSystemTextAndUpdate(u"was deleted:"_s, text);

    auto deletedText = original.messageText;
    const auto limit = getSettings()->deletedMessageLengthLimit.getValue();
    if (limit > 0 && deletedText.length() > limit)
    {
        deletedText = deletedText.left(limit) % u'…';
    }
    builder
        .emplace<TextElement>(deletedText, MessageElementFlag::Text,
                              MessageColor::Text)
        ->setLink({Link::JumpToMessage, original.id});
    text += deletedText;

    builder->timeoutUser = u"msg:" % original.id;
    builder->messageText = text;
    builder->searchText = text;
    return builder.release();
}

MessagePtrMut YouTubeMessageBuilder::makeAuthorRemovedMessage(
    YouTubeChannel *channel, const Message &lastMessage)
{
    YouTubeMessageBuilder builder(systemMessage, channel,
                                  QDateTime::currentDateTime());
    builder->flags.set(MessageFlag::DoNotTriggerNotification,
                       MessageFlag::Timeout, MessageFlag::ModerationAction);
    builder->loginName = lastMessage.loginName;
    builder->userID = lastMessage.userID;
    builder->timeoutUser = lastMessage.loginName;

    QString text;
    builder.emplaceSystemTextAndUpdate(u"All messages from"_s, text);
    builder.appendMentionedUser(lastMessage.displayName, text);
    builder.emplace<TextElement>(u"were removed."_s, MessageElementFlag::Text,
                                 MessageColor::System);
    text += u"were removed.";

    builder->messageText = text;
    builder->searchText = text;
    return builder.release();
}

MessagePtrMut YouTubeMessageBuilder::makeLiveMessage(YouTubeChannel *channel,
                                                     const QString &title)
{
    YouTubeMessageBuilder builder(systemMessage, channel,
                                  QDateTime::currentDateTime());
    builder->flags.set(MessageFlag::DoNotTriggerNotification);

    const bool withTitle =
        getSettings()->showTitleInLiveMessage && !title.isEmpty();
    const QString rest = withTitle ? u"is live: " % title : u"is live!"_s;

    builder.appendStreamLink(MessageColor::Text);
    builder.emplace<TextElement>(rest, MessageElementFlag::Text,
                                 MessageColor::Text);

    const QString text = channel->getDisplayName() % ' ' % rest;
    builder->messageText = text;
    builder->searchText = text;
    return builder.release();
}

MessagePtrMut YouTubeMessageBuilder::makeOfflineMessage(YouTubeChannel *channel)
{
    YouTubeMessageBuilder builder(systemMessage, channel,
                                  QDateTime::currentDateTime());
    builder->flags.set(MessageFlag::DoNotTriggerNotification);

    builder.appendStreamLink(MessageColor::System);
    builder.emplace<TextElement>(u"is now offline."_s, MessageElementFlag::Text,
                                 MessageColor::System);

    const QString text = channel->getDisplayName() % u" is now offline.";
    builder->messageText = text;
    builder->searchText = text;
    return builder.release();
}

QColor YouTubeMessageBuilder::colorForUser(const QString &userID, bool isOwner,
                                           bool isModerator)
{
    if (isOwner)
    {
        return OWNER_COLOR;
    }
    if (isModerator)
    {
        return MODERATOR_COLOR;
    }
    if (!getSettings()->colorizeNicknames)
    {
        // Same as for Twitch users without a color
        return {153, 153, 153};
    }

    // getRandomColor() only considers digits. Hash the ID to get a number that
    // depends on all characters (this must be the same after a restart).
    uint32_t hash = 0;
    for (const auto c : userID)
    {
        hash = (hash * 31) + c.unicode();
    }
    return getRandomColor(QString::number(hash >> 1));
}

void YouTubeMessageBuilder::setAuthor(const youtube::ChatItem &item)
{
    this->message().displayName = item.authorName;
    this->message().loginName = item.authorName.toLower();
    this->message().userID = item.authorID;

    const auto color =
        colorForUser(item.authorID, item.isOwner, item.isModerator);
    this->message().usernameColor = color;
    this->channel()->setUserColor(item.authorName, color);
}

void YouTubeMessageBuilder::appendChannelName()
{
    this->emplace<TextElement>('#' % this->channel()->getDisplayName(),
                               MessageElementFlag::ChannelName,
                               MessageColor::System)
        ->setLink(
            {Link::JumpToChannel, u":youtube:" % this->channel()->getName()});
}

void YouTubeMessageBuilder::appendBadges(const youtube::ChatItem &item)
{
    if (item.isOwner)
    {
        this->emplace<BadgeElement>(YouTubeBadges::owner(),
                                    MessageElementFlag::BadgeChannelAuthority);
    }
    if (item.isModerator)
    {
        this->emplace<BadgeElement>(YouTubeBadges::moderator(),
                                    MessageElementFlag::BadgeChannelAuthority);
    }
    if (!item.memberBadgeUrl.isEmpty())
    {
        this->emplace<BadgeElement>(
            YouTubeBadges::member(item.memberBadgeUrl, item.memberBadgeTooltip),
            MessageElementFlag::BadgeSubscription);
    }
    if (item.isVerified)
    {
        this->emplace<BadgeElement>(YouTubeBadges::verified(),
                                    MessageElementFlag::BadgeVanity);
    }

    const auto currentUser = getApp()->getAccounts()->youtube.current();
    if (!currentUser->isAnonymous() &&
        currentUser->channelID() == item.authorID)
    {
        this->channel()->setMod(item.isModerator);
    }
}

void YouTubeMessageBuilder::appendUsername()
{
    this->emplace<TextElement>(displayedUsername(this->message()) % ':',
                               MessageElementFlags{
                                   MessageElementFlag::Username,
                                   MessageElementFlag::YouTubeUsername,
                               },
                               this->message().usernameColor,
                               FontStyle::ChatMediumBold)
        ->setLink({Link::UserInfo, this->message().displayName});
}

void YouTubeMessageBuilder::appendMentionedUser(const QString &username,
                                                QString &text)
{
    this->emplace<MentionElement>(username, username, MessageColor::System,
                                  this->channel()->getUserColor(username))
        ->addFlags(MessageElementFlag::YouTubeUsername);
    text += username % ' ';
}

void YouTubeMessageBuilder::appendStreamLink(MessageColor color)
{
    this->emplace<TextElement>(this->channel()->getDisplayName(),
                               MessageElementFlag::Text, color,
                               FontStyle::ChatMediumBold)
        ->setLink({Link::Url, this->channel()->streamUrl()});
}

}  // namespace chatterino
