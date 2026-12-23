// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/youtube/YouTubeParser.hpp"

#include <boost/json/parse.hpp>
#include <QRegularExpression>
#include <QStringBuilder>
#include <QUrlQuery>

#include <algorithm>

namespace {

using namespace chatterino;
using namespace chatterino::youtube;
using namespace Qt::Literals;

const QRegularExpression &channelIDRegex()
{
    static const QRegularExpression re(u"^UC[A-Za-z0-9_-]{22}$"_s);
    return re;
}

/// Marks video IDs in ChannelInput::value
constexpr QStringView VIDEO_ID_PREFIX = u"v=";

const QRegularExpression &videoIDRegex()
{
    static const QRegularExpression re(u"^[A-Za-z0-9_-]{11}$"_s);
    return re;
}

const QRegularExpression &handleRegex()
{
    // Handles may use letters from many scripts
    static const QRegularExpression re(
        u"^[\\p{L}\\p{M}\\p{N}_.\u00b7-]{1,60}$"_s,
        QRegularExpression::UseUnicodePropertiesOption);
    return re;
}

std::optional<ChannelInput> makeHandle(QStringView name)
{
    if (name.startsWith('@'))
    {
        name = name.sliced(1);
    }
    if (!handleRegex().matchView(name).hasMatch())
    {
        return std::nullopt;
    }
    return ChannelInput{
        .kind = ChannelInput::Kind::Handle,
        .value = u'@' % name.toString().toLower(),
    };
}

std::optional<ChannelInput> makeChannelID(QStringView id)
{
    if (!channelIDRegex().matchView(id).hasMatch())
    {
        return std::nullopt;
    }
    return ChannelInput{
        .kind = ChannelInput::Kind::ChannelID,
        .value = id.toString(),
    };
}

std::optional<ChannelInput> makeVideoID(QStringView id)
{
    if (!videoIDRegex().matchView(id).hasMatch())
    {
        return std::nullopt;
    }
    return ChannelInput{
        .kind = ChannelInput::Kind::VideoID,
        .value = VIDEO_ID_PREFIX % id,
    };
}

bool isYouTubeHost(const QString &host)
{
    return host == u"youtube.com" || host.endsWith(u".youtube.com") ||
           host == u"youtu.be" || host == u"youtube-nocookie.com" ||
           host == u"www.youtube-nocookie.com";
}

std::optional<ChannelInput> parseUrl(const QUrl &url)
{
    const auto host = url.host().toLower();
    if (!isYouTubeHost(host))
    {
        return std::nullopt;
    }

    const auto segments =
        url.path(QUrl::FullyDecoded).split('/', Qt::SkipEmptyParts);

    if (host == u"youtu.be")
    {
        if (segments.empty())
        {
            return std::nullopt;
        }
        return makeVideoID(segments[0]);
    }

    // /watch?v= and /live_chat?v=
    if (auto id = QUrlQuery(url).queryItemValue(u"v"_s); !id.isEmpty())
    {
        return makeVideoID(id);
    }

    if (segments.empty())
    {
        return std::nullopt;
    }
    if (segments[0].startsWith('@'))
    {
        return makeHandle(segments[0]);
    }
    if (segments.size() < 2)
    {
        return std::nullopt;
    }
    if (segments[0] == u"channel")
    {
        return makeChannelID(segments[1]);
    }
    if (segments[0] == u"live" || segments[0] == u"shorts" ||
        segments[0] == u"embed" || segments[0] == u"video" ||
        segments[0] == u"v")
    {
        return makeVideoID(segments[1]);
    }
    return std::nullopt;
}

/// Find the end of the object starting at `text[0]`
std::optional<std::string_view> matchBraces(std::string_view text)
{
    size_t depth = 0;
    bool inString = false;
    for (size_t i = 0; i < text.size(); i++)
    {
        const char c = text[i];
        if (inString)
        {
            if (c == '\\')
            {
                i++;  // skip the escaped character
            }
            else if (c == '"')
            {
                inString = false;
            }
            continue;
        }

        if (c == '"')
        {
            inString = true;
        }
        else if (c == '{')
        {
            depth++;
        }
        else if (c == '}')
        {
            depth--;
            if (depth == 0)
            {
                return text.substr(0, i + 1);
            }
        }
    }
    return std::nullopt;
}

/// Returns the text between `prefix` and the next quote.
std::string_view quotedAfter(std::string_view html, std::string_view prefix)
{
    auto start = html.find(prefix);
    if (start == std::string_view::npos)
    {
        return {};
    }
    start += prefix.size();
    auto end = html.find('"', start);
    if (end == std::string_view::npos)
    {
        return {};
    }
    return html.substr(start, end - start);
}

QString fromUtf8(std::string_view sv)
{
    return QString::fromUtf8(sv.data(), static_cast<qsizetype>(sv.size()));
}

QString decodeHtmlEntities(QString text)
{
    // The titles only contain these.
    return text.replace(u"&quot;"_s, u"\""_s)
        .replace(u"&#39;"_s, u"'"_s)
        .replace(u"&lt;"_s, u"<"_s)
        .replace(u"&gt;"_s, u">"_s)
        .replace(u"&amp;"_s, u"&"_s);
}

/// Numbers are often sent as strings
int64_t looseInt(BoostJsonValue value)
{
    if (value.isString())
    {
        return value.toQString().toLongLong();
    }
    return value.toInt64();
}

std::optional<uint64_t> parseViewerCount(const QString &text)
{
    bool ok = false;
    auto count = text.toULongLong(&ok);
    if (!ok)
    {
        return std::nullopt;
    }
    return count;
}

/// Add a scheme or host to the relative URLs used by YouTube
QString absoluteUrl(const QString &url)
{
    if (url.startsWith(u"//"))
    {
        return u"https:" % url;
    }
    if (url.startsWith('/'))
    {
        return u"https://www.youtube.com" % url;
    }
    return url;
}

QString resolveEndpointUrl(BoostJsonValue endpoint)
{
    if (auto videoID = endpoint["watchEndpoint"]["videoId"].toQString();
        !videoID.isEmpty())
    {
        return u"https://www.youtube.com/watch?v=" % videoID;
    }

    auto target = absoluteUrl(endpoint["urlEndpoint"]["url"].toQString());
    if (target.isEmpty())
    {
        // Something inside of YouTube, like a hashtag.
        return {};
    }

    // External links go through https://www.youtube.com/redirect?q=<target>
    const QUrl url(target);
    if (isYouTubeHost(url.host().toLower()) && url.path() == u"/redirect")
    {
        auto actual = QUrlQuery(url).queryItemValue(u"q"_s, QUrl::FullyDecoded);
        if (!actual.isEmpty())
        {
            return actual;
        }
    }
    return target;
}

std::pair<QString, QString> parseThumbnails(BoostJsonValue image)
{
    // These are sorted by size (24px and 48px for emoji). Emoji provided by
    // YouTube might only have one.
    const auto thumbnails = image["thumbnails"].toArray();
    if (thumbnails.empty())
    {
        return {};
    }
    auto first = absoluteUrl(thumbnails[0]["url"].toQString());
    if (thumbnails.size() == 1)
    {
        return {first, {}};
    }
    return {first, absoluteUrl(thumbnails[1]["url"].toQString())};
}

std::vector<Run> parseRuns(BoostJsonValue message)
{
    std::vector<Run> runs;
    if (auto simple = message["simpleText"].toQString(); !simple.isEmpty())
    {
        runs.emplace_back(Run{.text = simple, .url = {}, .emoji = {}});
        return runs;
    }

    for (auto run : message["runs"].toArray())
    {
        auto emoji = run["emoji"];
        if (!emoji.isObject())
        {
            runs.emplace_back(Run{
                .text = run["text"].toQString(),
                .url = resolveEndpointUrl(run["navigationEndpoint"]),
                .emoji = {},
            });
            continue;
        }

        auto [url, url2x] = parseThumbnails(emoji["image"]);
        Emoji parsed{
            .id = emoji["emojiId"].toQString(),
            .shortcut = emoji["shortcuts"].toArray()[0].toQString(),
            .url = url,
            .url2x = url2x,
            .isCustom = emoji["isCustomEmoji"].toBool(),
        };
        if (parsed.shortcut.isEmpty() && parsed.isCustom)
        {
            const auto term = emoji["searchTerms"].toArray()[0].toQString();
            if (!term.isEmpty())
            {
                parsed.shortcut = ':' % term % ':';
            }
        }
        QString text = parsed.isCustom ? parsed.shortcut : parsed.id;
        runs.emplace_back(Run{
            .text = text,
            .url = {},
            .emoji = std::move(parsed),
        });
    }
    return runs;
}

QString runsToText(const std::vector<Run> &runs)
{
    QString text;
    for (const auto &run : runs)
    {
        text += run.url.isEmpty() ? run.text : run.url;
    }
    return text;
}

QString parseText(BoostJsonValue message)
{
    return runsToText(parseRuns(message)).simplified();
}

void parseAuthor(BoostJsonValue renderer, ChatItem &item)
{
    item.authorName = parseText(renderer["authorName"]);
    if (item.authorName.startsWith('@'))
    {
        item.authorName.removeFirst();
    }

    for (auto badge : renderer["authorBadges"].toArray())
    {
        auto badgeRenderer = badge["liveChatAuthorBadgeRenderer"];
        const auto type = badgeRenderer["icon"]["iconType"].toStringView();
        if (type == "OWNER")
        {
            item.isOwner = true;
        }
        else if (type == "MODERATOR")
        {
            item.isModerator = true;
        }
        else if (type == "VERIFIED")
        {
            item.isVerified = true;
        }
        else if (badgeRenderer["customThumbnail"].isObject())
        {
            auto [url, url2x] =
                parseThumbnails(badgeRenderer["customThumbnail"]);
            item.memberBadgeUrl = url2x.isEmpty() ? url : url2x;
            item.memberBadgeTooltip = badgeRenderer["tooltip"].toQString();
        }
    }
}

void parseCommon(BoostJsonValue renderer, ChatItem &item)
{
    item.id = renderer["id"].toQString();
    if (auto usec = looseInt(renderer["timestampUsec"]); usec > 0)
    {
        item.timestamp = QDateTime::fromMSecsSinceEpoch(usec / 1000);
    }
    item.authorID = renderer["authorExternalChannelId"].toQString();
    parseAuthor(renderer, item);
}

std::optional<ChatItem> parseItem(BoostJsonValue item)
{
    using Kind = ChatItem::Kind;
    ChatItem parsed;

    if (auto r = item["liveChatTextMessageRenderer"]; r.isObject())
    {
        parsed.kind = Kind::Text;
        parseCommon(r, parsed);
        parsed.runs = parseRuns(r["message"]);
    }
    else if (auto r = item["liveChatPaidMessageRenderer"]; r.isObject())
    {
        parsed.kind = Kind::Paid;
        parseCommon(r, parsed);
        parsed.amount = parseText(r["purchaseAmountText"]);
        parsed.runs = parseRuns(r["message"]);
    }
    else if (auto r = item["liveChatPaidStickerRenderer"]; r.isObject())
    {
        parsed.kind = Kind::Sticker;
        parseCommon(r, parsed);
        parsed.amount = parseText(r["purchaseAmountText"]);
        parsed.header =
            r["sticker"]["accessibility"]["accessibilityData"]["label"]
                .toQString();
    }
    else if (auto r = item["liveChatMembershipItemRenderer"]; r.isObject())
    {
        parsed.kind = Kind::Membership;
        parseCommon(r, parsed);
        // Milestones ("Member for 6 months") have a primary text and use the
        // subtext for the name of the tier. New members only have a subtext.
        parsed.header = parseText(r["headerPrimaryText"]);
        if (parsed.header.isEmpty())
        {
            parsed.header = parseText(r["headerSubtext"]);
        }
        parsed.runs = parseRuns(r["message"]);
    }
    else if (auto r =
                 item["liveChatSponsorshipsGiftPurchaseAnnouncementRenderer"];
             r.isObject())
    {
        parsed.kind = Kind::MembershipGift;
        parseCommon(r, parsed);
        auto header = r["header"]["liveChatSponsorshipsHeaderRenderer"];
        parseAuthor(header, parsed);
        parsed.header = parseText(header["primaryText"]);
    }
    else if (auto r =
                 item["liveChatSponsorshipsGiftRedemptionAnnouncementRenderer"];
             r.isObject())
    {
        parsed.kind = Kind::MembershipRedemption;
        parseCommon(r, parsed);
        parsed.header = parseText(r["message"]);
    }
    else if (auto r = item["giftMessageViewModel"]; r.isObject())
    {
        parsed.kind = Kind::Gift;
        parsed.id = r["id"].toQString();
        parsed.authorName = r["authorName"]["content"].toQString().trimmed();
        if (parsed.authorName.startsWith('@'))
        {
            parsed.authorName.removeFirst();
        }
        parsed.header = r["text"]["content"].toQString();
    }
    else if (auto r = item["liveChatViewerEngagementMessageRenderer"];
             r.isObject())
    {
        parsed.kind = Kind::Notice;
        parseCommon(r, parsed);
        parsed.runs = parseRuns(r["message"]);
        if (parsed.runs.empty())
        {
            return std::nullopt;
        }
    }
    else
    {
        // Placeholders and unknown types
        return std::nullopt;
    }

    if (parsed.id.isEmpty())
    {
        return std::nullopt;
    }
    return parsed;
}

}  // namespace

namespace chatterino::youtube {

QString ChannelInput::videoID() const
{
    if (this->kind != Kind::VideoID)
    {
        return {};
    }
    return this->value.sliced(VIDEO_ID_PREFIX.size());
}

QUrl ChannelInput::liveUrl() const
{
    QUrl url(u"https://www.youtube.com"_s);
    switch (this->kind)
    {
        case Kind::Handle:
            url.setPath('/' % this->value % u"/live", QUrl::DecodedMode);
            break;
        case Kind::ChannelID:
            url.setPath(u"/channel/" % this->value % u"/live");
            break;
        case Kind::VideoID:
            url.setPath(u"/watch"_s);
            url.setQuery(QUrlQuery{{u"v"_s, this->videoID()}});
            break;
    }
    return url;
}

std::optional<ChannelInput> parseChannelInput(QStringView input)
{
    input = input.trimmed();
    if (input.startsWith(u":youtube:"))
    {
        input = input.sliced(9);
    }
    if (input.isEmpty())
    {
        return std::nullopt;
    }

    if (input.contains('/'))
    {
        auto url = input.toString();
        if (!url.contains(u"://"))
        {
            url.prepend(u"https://");
        }
        return parseUrl(QUrl(url));
    }

    if (input.startsWith('@'))
    {
        return makeHandle(input);
    }
    if (auto channel = makeChannelID(input))
    {
        return channel;
    }
    if (input.startsWith(VIDEO_ID_PREFIX))
    {
        return makeVideoID(input.sliced(VIDEO_ID_PREFIX.size()));
    }
    return makeHandle(input);
}

std::optional<std::string_view> extractJsonObject(std::string_view html,
                                                  std::string_view marker)
{
    size_t pos = 0;
    while ((pos = html.find(marker, pos)) != std::string_view::npos)
    {
        pos += marker.size();

        // Only skip over what can be between the name and the object. The
        // marker is also used in other places.
        auto start = html.find_first_not_of("\"'] \t\r\n", pos);
        if (start == std::string_view::npos || html[start] != '=')
        {
            continue;
        }
        start = html.find_first_not_of(" \t\r\n", start + 1);
        if (start == std::string_view::npos || html[start] != '{')
        {
            continue;
        }
        return matchBraces(html.substr(start));
    }
    return std::nullopt;
}

LivePage parseLivePage(std::string_view html)
{
    LivePage page;

    const auto canonical =
        fromUtf8(quotedAfter(html, R"(<link rel="canonical" href=")"));
    if (auto input = parseChannelInput(canonical))
    {
        if (input->kind == ChannelInput::Kind::ChannelID)
        {
            page.channelID = input->value;
            page.channelTitle = decodeHtmlEntities(fromUtf8(
                quotedAfter(html, R"(<meta property="og:title" content=")")));
        }
        else if (input->kind == ChannelInput::Kind::VideoID)
        {
            page.videoID = input->videoID();
        }
    }

    // This only exists if the page shows a video.
    auto source = extractJsonObject(html, "ytInitialPlayerResponse");
    if (!source)
    {
        return page;
    }
    auto json = parseJson(*source);
    if (!json)
    {
        return page;
    }

    const BoostJsonValue root(*json);
    const auto details = root["videoDetails"];
    const auto microformat = root["microformat"]["playerMicroformatRenderer"];
    const auto broadcast = microformat["liveBroadcastDetails"];
    if (auto id = details["videoId"].toQString(); !id.isEmpty())
    {
        page.videoID = id;
    }
    page.channelID = details["channelId"].toQString(page.channelID);
    page.channelTitle = details["author"].toQString(page.channelTitle);
    page.title = details["title"].toQString();
    page.unavailableReason = root["playabilityStatus"]["reason"].toQString();
    page.isUpcoming = details["isUpcoming"].toBool();
    // `isLive` is also set for some scheduled streams.
    page.isLive = !page.isUpcoming && (details["isLive"].toBool() ||
                                       broadcast["isLiveNow"].toBool());
    if (!page.videoID.isEmpty())
    {
        // The largest thumbnail in the response has an unknown size and might
        // be huge. This one always exists.
        page.thumbnailUrl =
            u"https://i.ytimg.com/vi/" % page.videoID % u"/mqdefault_live.jpg";
    }
    page.startedAt = QDateTime::fromString(
        broadcast["startTimestamp"].toQString(), Qt::ISODate);
    if (page.isLive)
    {
        page.viewerCount = parseViewerCount(
            fromUtf8(quotedAfter(html, R"("originalViewCount":")")));
    }

    return page;
}

BoostJsonArray ChatPage::initialActions() const
{
    return BoostJsonValue(
               this->initialData)["contents"]["liveChatRenderer"]["actions"]
        .toArray();
}

ChatPage parseChatPage(std::string_view html)
{
    ChatPage page;
    page.apiKey = fromUtf8(quotedAfter(html, R"("INNERTUBE_API_KEY":")"));
    page.clientVersion =
        fromUtf8(quotedAfter(html, R"("INNERTUBE_CLIENT_VERSION":")"));

    auto source = extractJsonObject(html, "ytInitialData");
    if (!source)
    {
        return page;
    }
    auto json = parseJson(*source);
    if (!json)
    {
        return page;
    }
    page.initialData = std::move(*json);

    const auto contents = BoostJsonValue(page.initialData)["contents"];
    const auto chat = contents["liveChatRenderer"];
    if (!chat.isObject())
    {
        page.unavailableReason = parseText(contents["messageRenderer"]["text"]);
        return page;
    }

    // The first item is "Top chat", which hides some messages.
    page.continuation =
        chat["header"]["liveChatHeaderRenderer"]["viewSelector"]
            ["sortFilterSubMenuRenderer"]["subMenuItems"]
                .toArray()[1]["continuation"]["reloadContinuationData"]
                          ["continuation"]
                .toQString();
    if (page.continuation.isEmpty())
    {
        const auto first = chat["continuations"].toArray()[0];
        for (std::string_view type :
             {"invalidationContinuationData", "timedContinuationData",
              "reloadContinuationData"})
        {
            page.continuation = first[type]["continuation"].toQString();
            if (!page.continuation.isEmpty())
            {
                break;
            }
        }
    }

    return page;
}

QString ChatItem::text() const
{
    return runsToText(this->runs);
}

std::vector<Action> parseActions(BoostJsonArray actions)
{
    std::vector<Action> parsed;
    parsed.reserve(actions.size());

    for (auto action : actions)
    {
        if (auto add = action["addChatItemAction"]; add.isObject())
        {
            if (auto item = parseItem(add["item"]))
            {
                parsed.emplace_back(AddItem{std::move(*item)});
            }
        }
        else if (auto replace = action["replaceChatItemAction"];
                 replace.isObject())
        {
            if (auto item = parseItem(replace["replacementItem"]))
            {
                parsed.emplace_back(ReplaceItem{
                    .targetID = replace["targetItemId"].toQString(),
                    .item = std::move(*item),
                });
            }
        }
        else if (auto remove = action["removeChatItemAction"];
                 remove.isObject())
        {
            parsed.emplace_back(DeleteItem{remove["targetItemId"].toQString()});
        }
        else if (auto mark = action["markChatItemAsDeletedAction"];
                 mark.isObject())
        {
            parsed.emplace_back(DeleteItem{mark["targetItemId"].toQString()});
        }
        else if (auto remove = action["removeChatItemByAuthorAction"];
                 remove.isObject())
        {
            parsed.emplace_back(
                DeleteAuthor{remove["externalChannelId"].toQString()});
        }
        else if (auto mark = action["markChatItemsByAuthorAsDeletedAction"];
                 mark.isObject())
        {
            parsed.emplace_back(
                DeleteAuthor{mark["externalChannelId"].toQString()});
        }
    }

    return parsed;
}

PollResponse parsePollResponse(BoostJsonValue root)
{
    PollResponse response;
    const auto chat = root["continuationContents"]["liveChatContinuation"];
    if (!chat.isObject())
    {
        return response;
    }
    response.hasChat = true;

    const auto first = chat["continuations"].toArray()[0];
    for (std::string_view type :
         {"invalidationContinuationData", "timedContinuationData",
          "reloadContinuationData"})
    {
        const auto data = first[type];
        if (data.isObject())
        {
            response.continuation = data["continuation"].toQString();
            response.timeoutMs = static_cast<int>(
                std::clamp<int64_t>(looseInt(data["timeoutMs"]), 0, 600'000));
            break;
        }
    }
    response.actions = parseActions(chat["actions"].toArray());
    return response;
}

Metadata parseMetadata(BoostJsonValue root)
{
    Metadata metadata;
    for (auto action : root["actions"].toArray())
    {
        if (auto title = action["updateTitleAction"]; title.isObject())
        {
            metadata.title = parseText(title["title"]);
        }
        else if (auto viewers = action["updateViewershipAction"];
                 viewers.isObject())
        {
            const auto count = viewers["viewCount"]["videoViewCountRenderer"];
            if (const auto isLive = count["isLive"]; !isLive.isUndefined())
            {
                metadata.isLive = isLive.toBool();
            }
            metadata.viewerCount =
                parseViewerCount(count["originalViewCount"].toQString());
        }
    }
    return metadata;
}

std::optional<boost::json::value> parseJson(std::string_view source)
{
    boost::system::error_code ec;
    // The default nesting limit is 32. The initial chat data is close to that.
    auto value = boost::json::parse(source, ec, {},
                                    boost::json::parse_options{
                                        .max_depth = 256,
                                    });
    if (ec)
    {
        return std::nullopt;
    }
    return value;
}

}  // namespace chatterino::youtube
