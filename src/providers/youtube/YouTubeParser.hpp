// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "util/BoostJsonWrap.hpp"

#include <boost/json/value.hpp>
#include <QDateTime>
#include <QString>
#include <QUrl>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

/// Parsing of everything we get from youtube.com.
///
/// Nothing in here does any requests or depends on the application, so all of
/// this can be tested with fixtures.
namespace chatterino::youtube {

/// What a user typed to open a YouTube channel
struct ChannelInput {
    enum class Kind : std::uint8_t {
        /// `@handle`
        Handle,
        /// `UC...`
        ChannelID,
        /// A specific stream
        VideoID,
    };

    Kind kind = Kind::Handle;

    /// The normalized value.
    ///
    /// - Handle: lowercase with a leading '@'
    /// - ChannelID: the ID (case-sensitive)
    /// - VideoID: "v=" followed by the ID (case-sensitive). Without a prefix,
    ///   these look like handles.
    ///
    /// Passing this to #parseChannelInput() returns an equal value.
    QString value;

    /// The ID of the video. Empty if this isn't a video.
    QString videoID() const;

    /// The page that shows the current stream (if there is one)
    QUrl liveUrl() const;

    bool operator==(const ChannelInput &other) const = default;
};

/// Parse a handle, a channel ID, a video ID, or any URL containing one of them.
///
/// A name without a leading '@' is treated as a handle unless it has the exact
/// format of a channel ID. Many handles look like video IDs, so these need to be
/// part of a URL or start with "v=".
std::optional<ChannelInput> parseChannelInput(QStringView input);

/// Find `marker` followed by an assignment of a JSON object and return the text
/// of the object.
///
/// This handles both `var marker = {...};` and `window["marker"] = {...};`.
/// The end of the object is found by matching braces outside of strings.
std::optional<std::string_view> extractJsonObject(std::string_view html,
                                                  std::string_view marker);

/// The page from #ChannelInput::liveUrl()
struct LivePage {
    bool isLive = false;
    /// There's a scheduled stream
    bool isUpcoming = false;
    /// Set if the page shows a video
    QString videoID;
    /// Empty if this isn't the page of a channel or an available video
    QString channelID;
    /// Why the video can't be played (might be empty)
    QString unavailableReason;
    QString channelTitle;
    QString title;
    QString thumbnailUrl;
    std::optional<uint64_t> viewerCount;
    QDateTime startedAt;
};
LivePage parseLivePage(std::string_view html);

/// The page from the chat popout
struct ChatPage {
    QString apiKey;
    QString clientVersion;
    /// Empty if there's no chat
    QString continuation;
    /// The reason shown instead of the chat (if there's no chat)
    QString unavailableReason;
    /// The value of `ytInitialData`
    boost::json::value initialData;

    /// The messages shown when opening the chat
    BoostJsonArray initialActions() const;
};
ChatPage parseChatPage(std::string_view html);

struct Emoji {
    /// `{channel id}/{id}` for custom emoji and the actual emoji otherwise
    QString id;
    /// The first shortcut like `:name:`
    QString shortcut;
    QString url;
    QString url2x;
    bool isCustom = false;

    bool operator==(const Emoji &other) const = default;
};

struct Run {
    QString text;
    /// The full target if this is a link (YouTube shortens the text)
    QString url;
    std::optional<Emoji> emoji;

    bool operator==(const Run &other) const = default;
};

struct ChatItem {
    enum class Kind : std::uint8_t {
        Text,
        /// Super Chat
        Paid,
        /// Super Sticker
        Sticker,
        /// New members and milestones
        Membership,
        /// Someone bought memberships for others
        MembershipGift,
        /// Someone received a gifted membership
        MembershipRedemption,
        /// Gifts bought with jewels
        Gift,
        /// Information from YouTube without an author
        Notice,
    };

    Kind kind = Kind::Text;
    QString id;
    /// Might be invalid
    QDateTime timestamp;

    QString authorID;
    /// Without a leading '@'
    QString authorName;
    bool isOwner = false;
    bool isModerator = false;
    bool isVerified = false;
    QString memberBadgeUrl;
    QString memberBadgeTooltip;

    /// The formatted amount for paid items (e.g. "$5.00")
    QString amount;
    /// Describes the event for everything that's not a text (e.g.
    /// "Welcome to X!" or "Gifted 5 X memberships")
    QString header;
    std::vector<Run> runs;

    /// The text of all #runs
    QString text() const;
};

struct AddItem {
    ChatItem item;
};
struct ReplaceItem {
    QString targetID;
    ChatItem item;
};
struct DeleteItem {
    QString targetID;
};
struct DeleteAuthor {
    QString channelID;
};
using Action = std::variant<AddItem, ReplaceItem, DeleteItem, DeleteAuthor>;

/// Parse a list of chat actions. Unknown actions and items are skipped.
std::vector<Action> parseActions(BoostJsonArray actions);

struct PollResponse {
    /// False if the chat ended
    bool hasChat = false;
    /// Empty if there's nothing left to poll
    QString continuation;
    int timeoutMs = 0;
    std::vector<Action> actions;
};
PollResponse parsePollResponse(BoostJsonValue root);

/// Title and viewers of a running stream
struct Metadata {
    QString title;
    std::optional<uint64_t> viewerCount;
    /// Only set if YouTube explicitly told us whether the stream is live
    std::optional<bool> isLive;
};
Metadata parseMetadata(BoostJsonValue root);

/// Parse JSON with the nesting limit required for responses by YouTube
std::optional<boost::json::value> parseJson(std::string_view source);

}  // namespace chatterino::youtube
