// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/youtube/YouTubeParser.hpp"

#include "providers/youtube/YouTubeChannel.hpp"
#include "Test.hpp"

#include <QString>

#include <chrono>
#include <string>
#include <string_view>

using namespace chatterino;
using namespace chatterino::youtube;
using namespace Qt::Literals;
using namespace std::chrono_literals;

namespace {

using Kind = ChannelInput::Kind;

std::vector<Action> actionsFrom(std::string_view source)
{
    auto json = parseJson(source);
    if (!json)
    {
        ADD_FAILURE() << "Invalid JSON in test";
        return {};
    }
    return parseActions(BoostJsonValue(*json).toArray());
}

/// Get the item of the only action (which must be adding an item)
ChatItem singleItem(std::string_view source)
{
    auto actions = actionsFrom(source);
    if (actions.size() != 1 || !std::holds_alternative<AddItem>(actions[0]))
    {
        ADD_FAILURE() << "Expected exactly one added item";
        return {};
    }
    return std::get<AddItem>(actions[0]).item;
}

}  // namespace

TEST(YouTubeParser, parseChannelInput)
{
    struct Case {
        QString input;
        std::optional<ChannelInput> expected;
    };

    const ChannelInput handle{Kind::Handle, u"@lofigirl"_s};
    const ChannelInput channel{Kind::ChannelID, u"UCSJ4gkVC6NrvII8umztf0Ow"_s};
    const ChannelInput video{Kind::VideoID, u"v=4xDzrJKXOOY"_s};

    const std::vector<Case> cases{
        // handles
        {u"@LofiGirl"_s, handle},
        {u"  @lofigirl "_s, handle},
        {u"LofiGirl"_s, handle},
        {u":youtube:@lofigirl"_s, handle},
        {u"https://www.youtube.com/@LofiGirl"_s, handle},
        {u"https://www.youtube.com/@LofiGirl/live"_s, handle},
        {u"youtube.com/@LofiGirl/streams"_s, handle},
        {u"@a.b-c_d"_s, ChannelInput{Kind::Handle, u"@a.b-c_d"_s}},
        {u"@\u00c4pfel"_s, ChannelInput{Kind::Handle, u"@\u00e4pfel"_s}},
        // same format as a video ID
        {u"lofi_girl11"_s, ChannelInput{Kind::Handle, u"@lofi_girl11"_s}},
        {u"4xDzrJKXOOY"_s, ChannelInput{Kind::Handle, u"@4xdzrjkxooy"_s}},
        // channel IDs (case-sensitive)
        {u"UCSJ4gkVC6NrvII8umztf0Ow"_s, channel},
        {u"https://www.youtube.com/channel/UCSJ4gkVC6NrvII8umztf0Ow"_s,
         channel},
        {u"https://m.youtube.com/channel/UCSJ4gkVC6NrvII8umztf0Ow/live"_s,
         channel},
        // video IDs (case-sensitive)
        {u"v=4xDzrJKXOOY"_s, video},
        {u":youtube:v=4xDzrJKXOOY"_s, video},
        {u"https://www.youtube.com/watch?v=4xDzrJKXOOY&t=10s"_s, video},
        {u"https://www.youtube.com/live_chat?is_popout=1&v=4xDzrJKXOOY"_s,
         video},
        {u"https://www.youtube.com/live/4xDzrJKXOOY?si=abc"_s, video},
        {u"https://studio.youtube.com/video/4xDzrJKXOOY/livestreaming"_s,
         video},
        {u"youtu.be/4xDzrJKXOOY"_s, video},
        // invalid
        {u""_s, std::nullopt},
        {u"@"_s, std::nullopt},
        {u"foo bar"_s, std::nullopt},
        {u"v=foo"_s, std::nullopt},
        {u"https://www.youtube.com"_s, std::nullopt},
        {u"https://www.youtube.com/channel/foo"_s, std::nullopt},
        {u"https://www.youtube.com/watch?v=foo"_s, std::nullopt},
        {u"https://www.twitch.tv/@lofigirl"_s, std::nullopt},
        {u"https://notyoutube.com/@lofigirl"_s, std::nullopt},
    };

    for (const auto &[input, expected] : cases)
    {
        auto actual = parseChannelInput(input);
        ASSERT_EQ(actual.has_value(), expected.has_value())
            << input.toStdString();
        if (!actual)
        {
            continue;
        }
        EXPECT_EQ(actual->kind, expected->kind) << input.toStdString();
        EXPECT_EQ(actual->value, expected->value) << input.toStdString();

        // The value is what's saved in the layout
        EXPECT_EQ(parseChannelInput(actual->value), actual)
            << input.toStdString();
    }
}

TEST(YouTubeParser, liveUrl)
{
    EXPECT_EQ((ChannelInput{Kind::Handle, u"@foo"_s}).liveUrl().toString(),
              u"https://www.youtube.com/@foo/live");
    EXPECT_EQ((ChannelInput{Kind::ChannelID, u"UCSJ4gkVC6NrvII8umztf0Ow"_s})
                  .liveUrl()
                  .toString(),
              u"https://www.youtube.com/channel/UCSJ4gkVC6NrvII8umztf0Ow/live");
    EXPECT_EQ(
        (ChannelInput{Kind::VideoID, u"v=4xDzrJKXOOY"_s}).liveUrl().toString(),
        u"https://www.youtube.com/watch?v=4xDzrJKXOOY");
}

TEST(YouTubeParser, extractJsonObject)
{
    struct Case {
        std::string_view html;
        std::optional<std::string_view> expected;
    };

    const std::vector<Case> cases{
        // Braces and quotes in strings must not end the object.
        {
            R"js(<script>var foo = {"a":"}\"}{","b":{"c":1}};
            var bar = {"x":1};</script>)js",
            R"js({"a":"}\"}{","b":{"c":1}})js",
        },
        {
            R"js(window["foo"] = {"a":1};)js",
            R"js({"a":1})js",
        },
        {
            R"js(window['foo']={"a":"\\"};)js",
            R"js({"a":"\\"})js",
        },
        // Only assignments count
        {
            R"js(if (foo) {} use({"foo": 1}); foo={"b":2})js",
            R"js({"b":2})js",
        },
        {"foo = null;", std::nullopt},
        {R"js(foo = {"a":1)js", std::nullopt},
        {"", std::nullopt},
    };

    for (const auto &[html, expected] : cases)
    {
        EXPECT_EQ(extractJsonObject(html, "foo"), expected) << html;
    }
}

TEST(YouTubeParser, livePage)
{
    auto page = parseLivePage(R"(
<html><head>
<link rel="canonical" href="https://www.youtube.com/watch?v=4xDzrJKXOOY">
</head><body><script nonce="x">var ytInitialPlayerResponse = {
  "videoDetails": {
    "videoId": "4xDzrJKXOOY", "title": "music {24/7} \"live\"",
    "channelId": "UCSJ4gkVC6NrvII8umztf0Ow", "author": "Lofi Girl",
    "isLive": true, "isLiveContent": true
  },
  "microformat": {"playerMicroformatRenderer": {"liveBroadcastDetails": {
    "isLiveNow": true, "startTimestamp": "2026-11-03T18:00:39+00:00"
  }}}
};</script>
<script>var ytInitialData = {"x": {"isLive": true, "originalViewCount":"4731"}};</script>
</body></html>)");

    EXPECT_TRUE(page.isLive);
    EXPECT_FALSE(page.isUpcoming);
    EXPECT_EQ(page.videoID, u"4xDzrJKXOOY");
    EXPECT_EQ(page.channelID, u"UCSJ4gkVC6NrvII8umztf0Ow");
    EXPECT_EQ(page.channelTitle, u"Lofi Girl");
    EXPECT_EQ(page.title, u"music {24/7} \"live\"");
    EXPECT_EQ(page.viewerCount, 4731);
    EXPECT_EQ(page.startedAt.toSecsSinceEpoch(), 1793728839);
}

TEST(YouTubeParser, livePageOffline)
{
    auto page = parseLivePage(R"(
<link rel="canonical" href="https://www.youtube.com/channel/UCSJ4gkVC6NrvII8umztf0Ow">
<meta property="og:title" content="Q&amp;A &quot;Channel&quot;">
<script>var ytInitialData = {"videoId": "4xDzrJKXOOY"};</script>)");

    EXPECT_FALSE(page.isLive);
    EXPECT_EQ(page.videoID, QString());
    EXPECT_EQ(page.channelID, u"UCSJ4gkVC6NrvII8umztf0Ow");
    EXPECT_EQ(page.channelTitle, u"Q&A \"Channel\"");

    // Scheduled streams have a watch URL too
    page = parseLivePage(R"(
<link rel="canonical" href="https://www.youtube.com/watch?v=4xDzrJKXOOY">
<script>var ytInitialPlayerResponse = {"videoDetails": {
  "videoId": "4xDzrJKXOOY", "title": "soon", "author": "Lofi Girl",
  "channelId": "UCSJ4gkVC6NrvII8umztf0Ow", "isUpcoming": true, "isLive": true
}};</script>)");
    EXPECT_FALSE(page.isLive);
    EXPECT_TRUE(page.isUpcoming);
    EXPECT_EQ(page.title, u"soon");
}

TEST(YouTubeParser, livePageUnavailable)
{
    // Must be distinguishable from a channel that's offline
    auto page = parseLivePage(R"(
<link rel="canonical" href="undefined">
<script>var ytInitialPlayerResponse = {"playabilityStatus": {
  "status": "ERROR", "reason": "This video is unavailable"
}};</script>)");
    EXPECT_FALSE(page.isLive);
    EXPECT_EQ(page.channelID, QString());
    EXPECT_EQ(page.unavailableReason, u"This video is unavailable");

    page = parseLivePage("<html><head></head></html>");
    EXPECT_FALSE(page.isLive);
    EXPECT_EQ(page.channelID, QString());
    EXPECT_EQ(page.unavailableReason, QString());
}

TEST(YouTubeParser, chatPage)
{
    auto page = parseChatPage(R"(<script>ytcfg.set({
  "INNERTUBE_API_KEY":"the-key","INNERTUBE_CLIENT_VERSION":"2.20261222.00.00"
});</script><script>window["ytInitialData"] = {"contents":{"liveChatRenderer":{
  "continuations":[{"invalidationContinuationData":{"timeoutMs":10000,
    "continuation":"top-chat"}}],
  "header":{"liveChatHeaderRenderer":{"viewSelector":{
    "sortFilterSubMenuRenderer":{"subMenuItems":[
      {"title":"Top chat","continuation":{"reloadContinuationData":{
        "continuation":"top-chat"}}},
      {"title":"Live chat","continuation":{"reloadContinuationData":{
        "continuation":"all-messages"}}}
    ]}}}},
  "actions":[{"addChatItemAction":{"item":{"liveChatTextMessageRenderer":{
    "id":"1","message":{"runs":[{"text":"hi"}]}}}}}]
}}};</script>)");

    EXPECT_EQ(page.apiKey, u"the-key");
    EXPECT_EQ(page.clientVersion, u"2.20261222.00.00");
    EXPECT_EQ(page.continuation, u"all-messages");
    EXPECT_EQ(page.unavailableReason, QString());
    EXPECT_EQ(parseActions(page.initialActions()).size(), 1);
}

TEST(YouTubeParser, chatPageFallbackContinuation)
{
    auto page = parseChatPage(R"(var ytInitialData = {"contents":{
"liveChatRenderer":{"continuations":[{"timedContinuationData":{
  "continuation":"only"}}]}}};)");
    EXPECT_EQ(page.continuation, u"only");
    EXPECT_EQ(page.apiKey, QString());
}

TEST(YouTubeParser, chatPageDisabled)
{
    auto page = parseChatPage(R"(window["ytInitialData"] = {"contents":{
"messageRenderer":{"text":{"runs":[
  {"text":"Chat is disabled for this live stream."}]}}}};)");
    EXPECT_EQ(page.continuation, QString());
    EXPECT_EQ(page.unavailableReason,
              u"Chat is disabled for this live stream.");
    EXPECT_TRUE(page.initialActions().empty());

    EXPECT_EQ(parseChatPage("").continuation, QString());
}

TEST(YouTubeParser, textMessage)
{
    auto item = singleItem(R"json([{
  "clickTrackingParams": "x",
  "addChatItemAction": {"clientId": "y", "item": {
    "liveChatTextMessageRenderer": {
      "id": "msg-id",
      "timestampUsec": "1798004555253003",
      "authorExternalChannelId": "UCxh6RiaDtNYrzIiWxvehwaQ",
      "authorName": {"simpleText": "@some-user"},
      "authorBadges": [
        {"liveChatAuthorBadgeRenderer": {"icon": {"iconType": "MODERATOR"},
          "tooltip": "Moderator"}},
        {"liveChatAuthorBadgeRenderer": {"tooltip": "Member (6 months)",
          "customThumbnail": {"thumbnails": [
            {"url": "https://example.com/16", "width": 16, "height": 16},
            {"url": "https://example.com/32", "width": 32, "height": 32}]}}}
      ],
      "message": {"runs": [
        {"text": "hello "},
        {"emoji": {"emojiId": "UCkszU2WH9gy1mb0dV-11UJg/7cIfY5niDOmSkNAP",
          "shortcuts": [":eyes-purple:", ":other:"],
          "image": {"thumbnails": [
            {"url": "https://example.com/24", "width": 24, "height": 24},
            {"url": "https://example.com/48", "width": 48, "height": 48}]},
          "isCustomEmoji": true}},
        {"emoji": {"emojiId": "🐼", "shortcuts": [":panda:"],
          "image": {"thumbnails": [{"url": "https://example.com/panda"}]}}},
        {"text": "https://example.com/very...", "navigationEndpoint": {
          "urlEndpoint": {"url":
"https://www.youtube.com/redirect?event=live_chat&q=https%3A%2F%2Fexample.com%2Fvery%2Flong%3Fa%3Db"
        }}}
      ]}
    }}}
}])json");

    EXPECT_EQ(item.kind, ChatItem::Kind::Text);
    EXPECT_EQ(item.id, u"msg-id");
    EXPECT_EQ(item.timestamp.toMSecsSinceEpoch(), 1798004555253);
    EXPECT_EQ(item.authorID, u"UCxh6RiaDtNYrzIiWxvehwaQ");
    EXPECT_EQ(item.authorName, u"some-user");
    EXPECT_FALSE(item.isOwner);
    EXPECT_TRUE(item.isModerator);
    EXPECT_FALSE(item.isVerified);
    EXPECT_EQ(item.memberBadgeTooltip, u"Member (6 months)");
    EXPECT_EQ(item.memberBadgeUrl, u"https://example.com/32");

    ASSERT_EQ(item.runs.size(), 4);
    EXPECT_EQ(item.runs[0].text, u"hello ");
    EXPECT_FALSE(item.runs[0].emoji.has_value());

    const Emoji customEmoji{
        .id = u"UCkszU2WH9gy1mb0dV-11UJg/7cIfY5niDOmSkNAP"_s,
        .shortcut = u":eyes-purple:"_s,
        .url = u"https://example.com/24"_s,
        .url2x = u"https://example.com/48"_s,
        .isCustom = true,
    };
    EXPECT_EQ(item.runs[1].text, u":eyes-purple:");
    EXPECT_TRUE(item.runs[1].emoji == customEmoji);

    ASSERT_TRUE(item.runs[2].emoji.has_value());
    EXPECT_FALSE(item.runs[2].emoji->isCustom);
    EXPECT_EQ(item.runs[2].text, u"\U0001f43c");
    EXPECT_EQ(item.runs[3].url, u"https://example.com/very/long?a=b");

    EXPECT_EQ(
        item.text(),
        u"hello :eyes-purple:\U0001f43chttps://example.com/very/long?a=b");
}

TEST(YouTubeParser, paidItems)
{
    auto paid = singleItem(R"([{"addChatItemAction": {"item": {
  "liveChatPaidMessageRenderer": {
    "id": "paid", "authorName": {"simpleText": "@donor"},
    "purchaseAmountText": {"simpleText": "$5.00"},
    "message": {"runs": [{"text": "great stream"}]}
}}}}])");
    EXPECT_EQ(paid.kind, ChatItem::Kind::Paid);
    EXPECT_EQ(paid.amount, u"$5.00");
    EXPECT_EQ(paid.authorName, u"donor");
    EXPECT_EQ(paid.text(), u"great stream");

    // Super Chats don't need a message
    paid = singleItem(R"([{"addChatItemAction": {"item": {
  "liveChatPaidMessageRenderer": {
    "id": "paid", "purchaseAmountText": {"simpleText": "1.000 \u20ac"}
}}}}])");
    EXPECT_EQ(paid.amount, u"1.000 \u20ac");
    EXPECT_TRUE(paid.runs.empty());

    auto sticker = singleItem(R"([{"addChatItemAction": {"item": {
  "liveChatPaidStickerRenderer": {
    "id": "sticker", "purchaseAmountText": {"simpleText": "$2.00"},
    "sticker": {"accessibility": {"accessibilityData": {"label": "a pear"}}}
}}}}])");
    EXPECT_EQ(sticker.kind, ChatItem::Kind::Sticker);
    EXPECT_EQ(sticker.amount, u"$2.00");
    EXPECT_EQ(sticker.header, u"a pear");
}

TEST(YouTubeParser, memberships)
{
    auto fresh = singleItem(R"([{"addChatItemAction": {"item": {
  "liveChatMembershipItemRenderer": {
    "id": "new", "authorName": {"simpleText": "@fan"},
    "headerSubtext": {"runs": [{"text": "Welcome to "}, {"text": "Club"},
      {"text": "!"}]}
}}}}])");
    EXPECT_EQ(fresh.kind, ChatItem::Kind::Membership);
    EXPECT_EQ(fresh.header, u"Welcome to Club!");

    auto milestone = singleItem(R"([{"addChatItemAction": {"item": {
  "liveChatMembershipItemRenderer": {
    "id": "old", "authorName": {"simpleText": "@fan"},
    "headerPrimaryText": {"runs": [{"text": "Member for "}, {"text": "6"},
      {"text": " months"}]},
    "headerSubtext": {"simpleText": "Club"},
    "message": {"runs": [{"text": "woo"}]}
}}}}])");
    EXPECT_EQ(milestone.header, u"Member for 6 months");
    EXPECT_EQ(milestone.text(), u"woo");

    auto gift = singleItem(R"([{"addChatItemAction": {"item": {
  "liveChatSponsorshipsGiftPurchaseAnnouncementRenderer": {
    "id": "gift", "authorExternalChannelId": "UCxh6RiaDtNYrzIiWxvehwaQ",
    "header": {"liveChatSponsorshipsHeaderRenderer": {
      "authorName": {"simpleText": "@gifter"},
      "primaryText": {"runs": [{"text": "Gifted "}, {"text": "5"},
        {"text": " Club memberships"}]}}}
}}}}])");
    EXPECT_EQ(gift.kind, ChatItem::Kind::MembershipGift);
    EXPECT_EQ(gift.authorName, u"gifter");
    EXPECT_EQ(gift.header, u"Gifted 5 Club memberships");
}

TEST(YouTubeParser, deletions)
{
    auto actions = actionsFrom(R"([
  {"removeChatItemAction": {"targetItemId": "a"}},
  {"markChatItemAsDeletedAction": {"targetItemId": "b",
    "deletedStateMessage": {"runs": [{"text": "[message deleted]"}]}}},
  {"removeChatItemByAuthorAction": {"externalChannelId": "UC1"}},
  {"markChatItemsByAuthorAsDeletedAction": {"externalChannelId": "UC2"}}
])");
    ASSERT_EQ(actions.size(), 4);
    ASSERT_TRUE(std::holds_alternative<DeleteItem>(actions[0]));
    EXPECT_EQ(std::get<DeleteItem>(actions[0]).targetID, u"a");
    ASSERT_TRUE(std::holds_alternative<DeleteItem>(actions[1]));
    EXPECT_EQ(std::get<DeleteItem>(actions[1]).targetID, u"b");
    ASSERT_TRUE(std::holds_alternative<DeleteAuthor>(actions[2]));
    EXPECT_EQ(std::get<DeleteAuthor>(actions[2]).channelID, u"UC1");
    ASSERT_TRUE(std::holds_alternative<DeleteAuthor>(actions[3]));
    EXPECT_EQ(std::get<DeleteAuthor>(actions[3]).channelID, u"UC2");
}

TEST(YouTubeParser, replaceAndUnknown)
{
    auto actions = actionsFrom(R"([
  {"replaceChatItemAction": {"targetItemId": "a", "replacementItem": {
    "liveChatTextMessageRenderer": {"id": "a",
      "message": {"runs": [{"text": "new"}]}}}}},
  {"replaceChatItemAction": {"targetItemId": "b", "replacementItem": {
    "liveChatPlaceholderItemRenderer": {"id": "b"}}}},
  {"addChatItemAction": {"item": {
    "liveChatPlaceholderItemRenderer": {"id": "c"}}}},
  {"addChatItemAction": {"item": {"somethingNew": {"id": "d"}}}},
  {"addLiveChatTickerItemAction": {"durationSec": "10"}},
  {}, null, 1
])");
    ASSERT_EQ(actions.size(), 1);
    ASSERT_TRUE(std::holds_alternative<ReplaceItem>(actions[0]));
    EXPECT_EQ(std::get<ReplaceItem>(actions[0]).targetID, u"a");
    EXPECT_EQ(std::get<ReplaceItem>(actions[0]).item.text(), u"new");
}

TEST(YouTubeParser, pollResponse)
{
    auto json = parseJson(R"({"continuationContents":{"liveChatContinuation":{
  "continuations":[{"timedContinuationData":{"timeoutMs":"5000",
    "continuation":"next"}}],
  "actions":[{"removeChatItemAction":{"targetItemId":"a"}}]}}})");
    ASSERT_TRUE(json);
    auto response = parsePollResponse(*json);
    EXPECT_TRUE(response.hasChat);
    EXPECT_EQ(response.continuation, u"next");
    EXPECT_EQ(response.timeoutMs, 5000);
    EXPECT_EQ(response.actions.size(), 1);

    // Chat ended
    json = parseJson(R"({"responseContext":{}})");
    ASSERT_TRUE(json);
    EXPECT_FALSE(parsePollResponse(*json).hasChat);
}

TEST(YouTubeParser, metadata)
{
    auto json = parseJson(R"({"actions":[
  {"updateViewershipAction":{"viewCount":{"videoViewCountRenderer":{
    "viewCount":{"simpleText":"4,792 watching now"},"isLive":true,
    "originalViewCount":"4792"}}}},
  {"updateTitleAction":{"title":{"runs":[{"text":"new title"}]}}}]})");
    ASSERT_TRUE(json);
    auto metadata = parseMetadata(*json);
    EXPECT_EQ(metadata.title, u"new title");
    EXPECT_EQ(metadata.viewerCount, 4792);
    EXPECT_EQ(metadata.isLive, true);

    json = parseJson(R"({"actions":[
  {"updateViewershipAction":{"viewCount":{"videoViewCountRenderer":{
    "isLive":false,"originalViewCount":"4792"}}}}]})");
    ASSERT_TRUE(json);
    EXPECT_EQ(parseMetadata(*json).isLive, false);

    json = parseJson(R"({"actions":[
  {"updateViewershipAction":{"viewCount":{"videoViewCountRenderer":{
    "originalViewCount":"4792"}}}}]})");
    ASSERT_TRUE(json);
    EXPECT_EQ(parseMetadata(*json).isLive, std::nullopt);
}

TEST(YouTubeChannel, errorDelay)
{
    EXPECT_EQ(errorDelay(1), 2s);
    EXPECT_EQ(errorDelay(2), 4s);
    EXPECT_EQ(errorDelay(5), 32s);
    EXPECT_EQ(errorDelay(8), 256s);
    EXPECT_EQ(errorDelay(9), 5min);
    EXPECT_EQ(errorDelay(1'000'000), 5min);
}

TEST(YouTubeChannel, chatRetryDelay)
{
    EXPECT_EQ(chatRetryDelay(0), 5s);
    EXPECT_EQ(chatRetryDelay(1), 5s);
    EXPECT_EQ(chatRetryDelay(2), 5s);
    EXPECT_EQ(chatRetryDelay(3), 8s);
    EXPECT_EQ(chatRetryDelay(4), 16s);
    EXPECT_EQ(chatRetryDelay(9), 5min);
    EXPECT_EQ(chatRetryDelay(1'000'000), 5min);
}

TEST(BoostJsonValue, arrayIndex)
{
    const auto json = parseJson(R"(["a", "b", "c"])");
    ASSERT_TRUE(json);
    const BoostJsonValue value(*json);
    EXPECT_EQ(value[0].toQString(), u"a");
    EXPECT_EQ(value[2].toQString(), u"c");
    EXPECT_TRUE(value[3].isUndefined());
}

TEST(YouTubeParser, deeplyNestedJson)
{
    // More than the default limit of Boost.JSON
    std::string source;
    for (int i = 0; i < 60; i++)
    {
        source += "[";
    }
    source += std::string(60, ']');
    EXPECT_TRUE(parseJson(source).has_value());
    EXPECT_FALSE(parseJson("{").has_value());
}
