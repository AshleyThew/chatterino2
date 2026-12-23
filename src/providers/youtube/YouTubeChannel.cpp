// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/youtube/YouTubeChannel.hpp"

#include "Application.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "common/QLogging.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "controllers/emotes/EmoteController.hpp"
#include "messages/Emote.hpp"
#include "messages/Image.hpp"
#include "messages/Link.hpp"
#include "messages/Message.hpp"
#include "messages/MessageElement.hpp"
#include "providers/bttv/BttvEmotes.hpp"
#include "providers/emoji/Emojis.hpp"
#include "providers/seventv/SeventvAPI.hpp"
#include "providers/seventv/SeventvEmotes.hpp"
#include "providers/twitch/TwitchIrcServer.hpp"
#include "providers/youtube/YouTubeAccount.hpp"
#include "providers/youtube/YouTubeApi.hpp"
#include "providers/youtube/YouTubeMessageBuilder.hpp"
#include "singletons/Settings.hpp"
#include "util/Helpers.hpp"
#include "util/Variant.hpp"

#include <QDebug>
#include <QDebugStateSaver>
#include <QJsonArray>
#include <QJsonObject>
#include <QStringBuilder>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <ranges>
#include <utility>

namespace {

using namespace chatterino;
using namespace Qt::Literals;
using namespace std::chrono_literals;

/// How often to check if a channel is live while it's offline
constexpr std::chrono::milliseconds LIVE_CHECK_INTERVAL = 60s;
/// How often to update the title and viewer count while a channel is live
constexpr std::chrono::milliseconds METADATA_INTERVAL = 60s;

/// Delay between requests while there are new messages
constexpr std::chrono::milliseconds MIN_POLL_DELAY = 2500ms;
/// Delay between requests if there are no messages
constexpr std::chrono::milliseconds MAX_POLL_DELAY = 10s;

constexpr std::chrono::milliseconds MAX_ERROR_DELAY = 5min;
constexpr std::chrono::milliseconds MIN_CHAT_RETRY_DELAY = 5s;
/// After this many errors, the chat is loaded from scratch
constexpr int MAX_POLL_ERRORS = 5;

constexpr size_t MAX_SEEN_IDS = 1000;

const QString INNERTUBE_BASE = u"https://www.youtube.com/youtubei/v1/"_s;

/// Set the headers required for youtube.com. It doesn't return the full pages
/// for unknown user agents.
NetworkRequest withBrowserHeaders(NetworkRequest &&request)
{
    return std::move(request)
        .header("User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) "
                              "AppleWebKit/537.36 (KHTML, like Gecko) "
                              "Chrome/140.0.0.0 Safari/537.36")
        .header("Accept-Language", "en-US,en;q=0.9")
        // This skips the cookie dialog shown in some countries.
        .ignoreSharedCookies()
        .header("Cookie", "SOCS=CAI");
}

std::string_view asStringView(const QByteArray &data)
{
    return {data.data(), static_cast<size_t>(data.size())};
}

QJsonObject innertubeContext(const QString &clientVersion)
{
    return {
        {
            "client"_L1,
            QJsonObject{
                {"clientName"_L1, "WEB"_L1},
                {"clientVersion"_L1, clientVersion},
                {"hl"_L1, "en"_L1},
                {"gl"_L1, "US"_L1},
            },
        },
    };
}

QUrl innertubeUrl(const QString &endpoint, const QString &apiKey)
{
    QUrl url(INNERTUBE_BASE % endpoint);
    QUrlQuery query{{u"prettyPrint"_s, u"false"_s}};
    if (!apiKey.isEmpty())
    {
        query.addQueryItem(u"key"_s, apiKey);
    }
    url.setQuery(query);
    return url;
}

EmotePtr findEmote(const std::shared_ptr<const EmoteMap> &emotes,
                   EmoteNameView name)
{
    auto it = emotes->find(name);
    if (it != emotes->end())
    {
        return it->second;
    }
    return nullptr;
}

}  // namespace

namespace chatterino {

std::chrono::milliseconds youtube::errorDelay(int nErrors)
{
    const auto exponent = std::clamp(nErrors - 1, 0, 10);
    return std::min<std::chrono::milliseconds>(2s * (1 << exponent),
                                               MAX_ERROR_DELAY);
}

std::chrono::milliseconds youtube::chatRetryDelay(int nFailures)
{
    return std::max(errorDelay(nFailures), MIN_CHAT_RETRY_DELAY);
}

YouTubeChannel::YouTubeChannel(const youtube::ChannelInput &input)
    : Channel(input.value, Type::YouTube)
    , ChannelChatters(static_cast<Channel &>(*this))
    , input_(input)
    , displayName_(input.value)
    , seventvEmotes_(std::make_shared<const EmoteMap>())
    , bttvEmotes_(std::make_shared<const EmoteMap>())
    , youtubeEmotes_(std::make_shared<const EmoteMap>())
{
    this->setMentionFlag(MessageElementFlag::YouTubeUsername);

    if (input.kind == youtube::ChannelInput::Kind::ChannelID)
    {
        this->channelID_ = input.value;
    }

    this->timer_.setSingleShot(true);
    QObject::connect(&this->timer_, &QTimer::timeout, [this] {
        switch (this->nextStep_)
        {
            case Step::CheckLive:
                this->checkLive();
                break;
            case Step::ConnectChat:
                this->connectChat();
                break;
            case Step::Poll:
                this->poll();
                break;
        }
    });

    this->metadataTimer_.setInterval(METADATA_INTERVAL);
    QObject::connect(&this->metadataTimer_, &QTimer::timeout, [this] {
        this->loadMetadata();
    });
}

YouTubeChannel::~YouTubeChannel() = default;

void YouTubeChannel::initialize()
{
    auto &accounts = getApp()->getAccounts()->youtube;
    this->accountID_ = accounts.current()->channelID();
    this->signalHolder_.managedConnect(accounts.currentUserChanged, [this] {
        this->handleAccountChanged();
    });
    this->signalHolder_.managedConnect(accounts.currentLoginExpired, [this] {
        this->addLoginMessage(
            u"Your YouTube login expired. You can log in again"_s);
    });

    if (!this->channelID_.isEmpty())
    {
        this->reloadEmotes(false);
    }
    this->checkLive();
}

std::shared_ptr<YouTubeChannel> YouTubeChannel::sharedFromThis()
{
    return std::static_pointer_cast<YouTubeChannel>(this->shared_from_this());
}

std::weak_ptr<YouTubeChannel> YouTubeChannel::weakFromThis()
{
    return this->sharedFromThis();
}

const QString &YouTubeChannel::getDisplayName() const
{
    return this->displayName_;
}

const QString &YouTubeChannel::getLocalizedName() const
{
    return this->displayName_;
}

const QString &YouTubeChannel::channelID() const
{
    return this->channelID_;
}

QString YouTubeChannel::streamUrl() const
{
    if (this->streamData_.isLive && !this->streamData_.videoID.isEmpty())
    {
        return u"https://www.youtube.com/watch?v=" % this->streamData_.videoID;
    }
    return this->input_.liveUrl().toString(QUrl::FullyEncoded);
}

const YouTubeChannel::StreamData &YouTubeChannel::streamData() const
{
    return this->streamData_;
}

bool YouTubeChannel::isLive() const
{
    return this->streamData_.isLive;
}

bool YouTubeChannel::canReconnect() const
{
    return true;
}

void YouTubeChannel::reconnect()
{
    this->timer_.stop();
    this->metadataTimer_.stop();
    this->generation_++;
    this->failedRequests_ = 0;
    this->chatFailures_ = 0;
    this->lastStatus_ = Status::None;
    this->setChatConnected(false);
    this->checkLive();
}

bool YouTubeChannel::isMod() const
{
    return this->isMod_;
}

void YouTubeChannel::setMod(bool mod)
{
    if (this->isMod_ == mod)
    {
        return;
    }
    this->isMod_ = mod;
    this->userStateChanged.invoke();
}

bool YouTubeChannel::isBroadcaster() const
{
    const auto account = getApp()->getAccounts()->youtube.current();
    return !account->isAnonymous() && account->channelID() == this->channelID_;
}

//
// Reading
//

void YouTubeChannel::schedule(Step step, std::chrono::milliseconds delay)
{
    this->nextStep_ = step;
    this->timer_.start(delay);
}

void YouTubeChannel::checkLive()
{
    withBrowserHeaders(NetworkRequest(this->input_.liveUrl()))
        .timeout(30'000)
        .onSuccess(
            [weak = this->weakFromThis(),
             generation = this->generation_](const NetworkResult &result) {
                auto self = weak.lock();
                if (!self || self->generation_ != generation)
                {
                    return;
                }
                self->handleLivePage(
                    youtube::parseLivePage(asStringView(result.getData())));
            })
        .onError([weak = this->weakFromThis(),
                  generation = this->generation_](const NetworkResult &result) {
            auto self = weak.lock();
            if (!self || self->generation_ != generation)
            {
                return;
            }
            self->failedRequests_++;

            qCWarning(chatterinoYouTube)
                << *self << "Failed to check if the channel is live:"
                << result.formatError();
            if (result.status() == 404)
            {
                self->addStatusMessage(
                    Status::NotFound, u"This YouTube channel doesn't exist."_s);
                self->setOffline();
                self->schedule(Step::CheckLive, MAX_ERROR_DELAY);
                return;
            }
            if (self->failedRequests_ == 3)
            {
                self->addStatusMessage(Status::LoadFailed,
                                       u"Failed to load the YouTube channel: " %
                                           result.formatError());
            }
            self->schedule(Step::CheckLive,
                           youtube::errorDelay(self->failedRequests_));
        })
        .execute();
}

void YouTubeChannel::handleLivePage(const youtube::LivePage &page)
{
    if (page.channelID.isEmpty())
    {
        // Every page of a channel or a video has this. YouTube sometimes
        // returns a page without any details, which doesn't tell us whether the
        // channel is live. Videos that don't exist end up here as well.
        this->failedRequests_++;
        qCWarning(chatterinoYouTube)
            << *this << "Got a page without a channel - video:" << page.videoID
            << "reason:" << page.unavailableReason;
        if (this->failedRequests_ == 3)
        {
            this->setOffline();
            this->addStatusMessage(
                Status::LoadFailed,
                page.unavailableReason.isEmpty()
                    ? u"Failed to load the YouTube channel: Unexpected response."_s
                    : QString(u"YouTube: " % page.unavailableReason));
        }
        this->schedule(Step::CheckLive,
                       youtube::errorDelay(this->failedRequests_));
        return;
    }
    this->failedRequests_ = 0;
    this->setChannelInfo(page.channelID, page.channelTitle);

    if (!page.isLive)
    {
        const auto status =
            page.isUpcoming ? Status::Upcoming : Status::Offline;
        const bool wasLive = this->streamData_.isLive;
        this->setOffline();
        if (wasLive)
        {
            // There's already a message for this.
            this->lastStatus_ = status;
        }
        else
        {
            this->addStatusMessage(
                status,
                page.isUpcoming
                    ? u"This YouTube stream hasn't started yet. The chat will "
                      u"connect once it's live."_s
                    : u"This YouTube channel is not live. The chat will "
                      u"connect once there's a stream."_s);
        }
        this->schedule(Step::CheckLive, LIVE_CHECK_INTERVAL);
        return;
    }

    const bool newStream =
        !this->streamData_.isLive || this->streamData_.videoID != page.videoID;
    const bool wasLive = std::exchange(this->streamData_.isLive, true);
    this->streamData_.videoID = page.videoID;
    this->streamData_.title = page.title;
    this->streamData_.thumbnailUrl = page.thumbnailUrl;
    this->streamData_.startedAt = page.startedAt;
    if (page.viewerCount)
    {
        this->streamData_.viewerCount = *page.viewerCount;
    }
    this->updateUptime();

    if (newStream)
    {
        this->lastStatus_ = Status::None;
        this->addMessage(
            YouTubeMessageBuilder::makeLiveMessage(this, page.title),
            MessageContext::Original);
    }
    if (!wasLive)
    {
        this->liveStatusChanged.invoke();
    }
    this->streamDataChanged.invoke();

    this->connectChat();
}

void YouTubeChannel::connectChat()
{
    QUrl url(u"https://www.youtube.com/live_chat"_s);
    url.setQuery(QUrlQuery{
        {u"is_popout"_s, u"1"_s},
        {u"v"_s, this->streamData_.videoID},
    });

    withBrowserHeaders(NetworkRequest(url))
        .timeout(30'000)
        .onSuccess(
            [weak = this->weakFromThis(),
             generation = this->generation_](const NetworkResult &result) {
                auto self = weak.lock();
                if (!self || self->generation_ != generation)
                {
                    return;
                }
                self->failedRequests_ = 0;
                self->handleChatPage(
                    youtube::parseChatPage(asStringView(result.getData())));
            })
        .onError([weak = this->weakFromThis(),
                  generation = this->generation_](const NetworkResult &result) {
            auto self = weak.lock();
            if (!self || self->generation_ != generation)
            {
                return;
            }
            qCWarning(chatterinoYouTube)
                << *self << "Failed to load the chat:" << result.formatError();
            self->addStatusMessage(
                Status::ChatFailed,
                u"Failed to load the YouTube chat: " % result.formatError());
            // The stream might have ended.
            self->disconnectChat();
        })
        .execute();
}

void YouTubeChannel::handleChatPage(const youtube::ChatPage &page)
{
    if (page.continuation.isEmpty() || page.clientVersion.isEmpty())
    {
        this->addStatusMessage(
            Status::ChatUnavailable,
            page.unavailableReason.isEmpty()
                ? u"The YouTube chat is not available."_s
                : QString(u"YouTube: " % page.unavailableReason));
        this->disconnectChat(LIVE_CHECK_INTERVAL);
        return;
    }

    this->apiKey_ = page.apiKey;
    this->clientVersion_ = page.clientVersion;
    this->continuation_ = page.continuation;
    this->nextPollIsHistory_ = true;
    this->pollDelay_ = MIN_POLL_DELAY;
    this->metadataTimer_.start();
    this->setChatConnected(true);

    this->handleActions(youtube::parseActions(page.initialActions()), true);

    // The page only has the "top" messages. Get the others immediately.
    this->schedule(Step::Poll, 0ms);
}

void YouTubeChannel::poll()
{
    withBrowserHeaders(NetworkRequest(innertubeUrl(u"live_chat/get_live_chat"_s,
                                                   this->apiKey_),
                                      NetworkRequestType::Post))
        .json(QJsonObject{
            {"context"_L1, innertubeContext(this->clientVersion_)},
            {"continuation"_L1, this->continuation_},
        })
        .hideRequestBody()
        .timeout(20'000)
        .onSuccess(
            [weak = this->weakFromThis(),
             generation = this->generation_](const NetworkResult &result) {
                auto self = weak.lock();
                if (!self || self->generation_ != generation)
                {
                    return;
                }
                self->failedRequests_ = 0;

                const auto json =
                    youtube::parseJson(asStringView(result.getData()));
                if (!json)
                {
                    qCWarning(chatterinoYouTube)
                        << *self << "Got invalid JSON for the chat";
                    self->disconnectChat();
                    return;
                }
                self->handlePollResponse(youtube::parsePollResponse(*json));
            })
        .onError([weak = this->weakFromThis(),
                  generation = this->generation_](const NetworkResult &result) {
            auto self = weak.lock();
            if (!self || self->generation_ != generation)
            {
                return;
            }
            self->failedRequests_++;
            qCWarning(chatterinoYouTube)
                << *self << "Failed to get messages:" << result.formatError();

            if (self->failedRequests_ >= MAX_POLL_ERRORS)
            {
                self->addStatusMessage(
                    Status::ChatFailed,
                    u"Lost connection to the YouTube chat: " %
                        result.formatError());
                self->disconnectChat();
                return;
            }
            self->schedule(Step::Poll,
                           youtube::errorDelay(self->failedRequests_));
        })
        .execute();
}

void YouTubeChannel::handlePollResponse(const youtube::PollResponse &response)
{
    this->handleActions(response.actions,
                        std::exchange(this->nextPollIsHistory_, false));

    if (!response.hasChat || response.continuation.isEmpty())
    {
        qCDebug(chatterinoYouTube) << *this << "Chat ended";
        this->disconnectChat();
        return;
    }
    this->continuation_ = response.continuation;
    // Only now we know that the chat works.
    this->chatFailures_ = 0;
    this->lastStatus_ = Status::None;
    this->connectedVideoID_ = this->streamData_.videoID;

    if (response.actions.empty())
    {
        // YouTube usually says 10s here, because it gets notified about new
        // messages.
        auto limit = MAX_POLL_DELAY;
        if (response.timeoutMs > 0)
        {
            limit = std::clamp<std::chrono::milliseconds>(
                std::chrono::milliseconds(response.timeoutMs), MIN_POLL_DELAY,
                MAX_POLL_DELAY);
        }
        this->pollDelay_ = std::min<std::chrono::milliseconds>(
            this->pollDelay_ + 1500ms, limit);
    }
    else
    {
        this->pollDelay_ = MIN_POLL_DELAY;
    }
    this->schedule(Step::Poll, this->pollDelay_);
}

void YouTubeChannel::loadMetadata()
{
    if (!this->chatConnected_)
    {
        return;
    }

    withBrowserHeaders(
        NetworkRequest(innertubeUrl(u"updated_metadata"_s, this->apiKey_),
                       NetworkRequestType::Post))
        .json(QJsonObject{
            {"context"_L1, innertubeContext(this->clientVersion_)},
            {"videoId"_L1, this->streamData_.videoID},
        })
        .hideRequestBody()
        .timeout(20'000)
        .onSuccess(
            [weak = this->weakFromThis(), generation = this->generation_,
             videoID = this->streamData_.videoID](const NetworkResult &result) {
                auto self = weak.lock();
                if (!self || self->generation_ != generation ||
                    self->streamData_.videoID != videoID ||
                    !self->streamData_.isLive)
                {
                    return;
                }
                if (const auto json =
                        youtube::parseJson(asStringView(result.getData())))
                {
                    self->handleMetadata(youtube::parseMetadata(*json));
                }
            })
        .onError([weak = this->weakFromThis()](const NetworkResult &result) {
            if (auto self = weak.lock())
            {
                qCDebug(chatterinoYouTube)
                    << *self
                    << "Failed to get metadata:" << result.formatError();
            }
        })
        .execute();
}

void YouTubeChannel::handleMetadata(const youtube::Metadata &metadata)
{
    if (metadata.isLive && !*metadata.isLive)
    {
        qCDebug(chatterinoYouTube) << *this << "Stream ended";
        this->disconnectChat();
        return;
    }

    if (!metadata.title.isEmpty())
    {
        this->streamData_.title = metadata.title;
    }
    if (metadata.viewerCount)
    {
        this->streamData_.viewerCount = *metadata.viewerCount;
    }
    this->updateUptime();
    this->streamDataChanged.invoke();
}

void YouTubeChannel::disconnectChat(std::chrono::milliseconds minDelay)
{
    this->chatFailures_++;
    // There might still be a request for the chat or the metadata.
    this->generation_++;
    this->metadataTimer_.stop();
    this->schedule(
        Step::CheckLive,
        std::max(youtube::chatRetryDelay(this->chatFailures_), minDelay));
    this->setChatConnected(false);
}

void YouTubeChannel::setChatConnected(bool connected)
{
    this->chatConnected_ = connected;
    this->updateCanSend();
}

void YouTubeChannel::updateCanSend()
{
    const bool canSend = this->canSendMessage();
    if (std::exchange(this->couldSend_, canSend) != canSend)
    {
        this->canSendChanged.invoke();
    }
}

void YouTubeChannel::handleAccountChanged()
{
    const auto account = getApp()->getAccounts()->youtube.current();
    // This is also called if only the tokens changed.
    if (this->accountID_ != account->channelID())
    {
        this->accountID_ = account->channelID();
        this->setMod(false);
    }
    this->updateCanSend();
}

void YouTubeChannel::setOffline()
{
    this->metadataTimer_.stop();
    this->chatFailures_ = 0;
    this->setChatConnected(false);

    if (!this->streamData_.isLive)
    {
        return;
    }
    this->addMessage(YouTubeMessageBuilder::makeOfflineMessage(this),
                     MessageContext::Original);
    this->streamData_ = {};
    this->liveStatusChanged.invoke();
    this->streamDataChanged.invoke();
}

void YouTubeChannel::updateUptime()
{
    if (!this->streamData_.startedAt.isValid())
    {
        this->streamData_.uptime.clear();
        return;
    }
    const auto minutes =
        std::max<qint64>(
            this->streamData_.startedAt.secsTo(QDateTime::currentDateTime()),
            0) /
        60;
    this->streamData_.uptime = QString::number(minutes / 60) % u"h " %
                               QString::number(minutes % 60) % u"m";
}

void YouTubeChannel::setChannelInfo(const QString &channelID,
                                    const QString &title)
{
    if (!title.isEmpty() && this->displayName_ != title)
    {
        this->displayName_ = title;
        this->displayNameChanged.invoke();
    }
    if (!channelID.isEmpty() && this->channelID_ != channelID)
    {
        this->channelID_ = channelID;
        this->reloadEmotes(false);
        this->userStateChanged.invoke();
    }
}

void YouTubeChannel::addStatusMessage(Status status, const QString &message)
{
    if (this->lastStatus_ == status)
    {
        return;
    }
    this->lastStatus_ = status;
    this->addSystemMessage(message);
}

void YouTubeChannel::handleActions(const std::vector<youtube::Action> &actions,
                                   bool isHistory)
{
    std::vector<MessagePtr> historyMessages;
    auto *history = isHistory ? &historyMessages : nullptr;

    for (const auto &action : actions)
    {
        std::visit(variant::Overloaded{
                       [&](const youtube::AddItem &add) {
                           this->addItem(add.item, history);
                       },
                       [&](const youtube::ReplaceItem &replace) {
                           // The target might be from the same response
                           auto pending = std::ranges::find_if(
                               historyMessages, [&](const auto &message) {
                                   return message->id == replace.targetID;
                               });
                           if (pending != historyMessages.end())
                           {
                               auto built = YouTubeMessageBuilder::makeMessages(
                                   this, replace.item);
                               if (built.message)
                               {
                                   this->rememberID(replace.item.id);
                                   built.message->flags.set(
                                       MessageFlag::RecentMessage);
                                   *pending = built.message;
                               }
                               return;
                           }

                           auto existing =
                               this->findMessageByID(replace.targetID);
                           if (!existing)
                           {
                               // Likely a placeholder, which we don't show
                               this->addItem(replace.item, history);
                               return;
                           }
                           auto built = YouTubeMessageBuilder::makeMessages(
                               this, replace.item);
                           if (built.message)
                           {
                               this->rememberID(replace.item.id);
                               this->replaceMessage(existing, built.message);
                           }
                       },
                       [&](const youtube::DeleteItem &del) {
                           this->deleteItem(del.targetID, history);
                       },
                       [&](const youtube::DeleteAuthor &del) {
                           this->deleteAuthor(del.channelID, history);
                       },
                   },
                   action);
    }

    // After reconnecting to the same stream, the new messages are the ones we
    // missed. These are always shown.
    const bool isReconnect =
        !this->connectedVideoID_.isEmpty() &&
        this->connectedVideoID_ == this->streamData_.videoID;

    // Just use the Twitch setting here (Kick does this as well).
    if (!historyMessages.empty() &&
        (isReconnect || getSettings()->loadTwitchMessageHistoryOnConnect))
    {
        std::ranges::stable_sort(historyMessages, {},
                                 [](const MessagePtr &message) {
                                     return message->timestamp;
                                 });
        this->fillInMissingMessages(historyMessages);
    }
}

void YouTubeChannel::addItem(const youtube::ChatItem &item,
                             std::vector<MessagePtr> *history)
{
    // The greeting is sent every time the chat is loaded.
    if (item.kind == youtube::ChatItem::Kind::Notice && history)
    {
        return;
    }
    if (!this->rememberID(item.id))
    {
        return;
    }

    auto built = YouTubeMessageBuilder::makeMessages(this, item);
    if (history)
    {
        for (const auto &message : {built.event, built.message})
        {
            if (message)
            {
                message->flags.set(MessageFlag::RecentMessage);
                history->emplace_back(message);
            }
        }
        return;
    }

    if (built.event)
    {
        this->addMessage(built.event, MessageContext::Original);
    }
    if (built.message)
    {
        this->addChatMessage(built.message, built.alert);
    }
}

void YouTubeChannel::addChatMessage(const MessagePtrMut &message,
                                    const HighlightAlert &alert)
{
    this->applySimilarityFilters(message);

    if (!message->flags.has(MessageFlag::Similar) ||
        (!getSettings()->hideSimilar &&
         getSettings()->shownSimilarTriggerHighlights))
    {
        MessageBuilder::triggerHighlights(this, alert);
    }

    if (message->flags.has(MessageFlag::Highlighted) &&
        message->flags.has(MessageFlag::ShowInMentions))
    {
        // This contains the mentions from all platforms
        getApp()->getTwitch()->getMentionsChannel()->addMessage(
            message, MessageContext::Original);
    }
    this->addMessage(message, MessageContext::Original);
}

void YouTubeChannel::deleteItem(const QString &messageID,
                                const std::vector<MessagePtr> *history)
{
    if (messageID.isEmpty())
    {
        return;
    }

    if (history)
    {
        for (const auto &message : *history)
        {
            if (message->id == messageID)
            {
                message->flags.set(MessageFlag::Disabled,
                                   MessageFlag::InvalidReplyTarget);
                return;
            }
        }
    }

    auto message = this->findMessageByID(messageID);
    if (!message || message->flags.has(MessageFlag::Disabled))
    {
        return;
    }
    message->flags.set(MessageFlag::Disabled, MessageFlag::InvalidReplyTarget);
    if (!getSettings()->hideDeletionActions)
    {
        this->addMessage(
            YouTubeMessageBuilder::makeDeletionMessage(this, *message),
            MessageContext::Original);
    }
}

void YouTubeChannel::deleteAuthor(const QString &authorID,
                                  const std::vector<MessagePtr> *history)
{
    if (authorID.isEmpty())
    {
        return;
    }

    if (history)
    {
        for (const auto &message : *history)
        {
            if (message->userID == authorID)
            {
                message->flags.set(MessageFlag::Disabled,
                                   MessageFlag::InvalidReplyTarget);
            }
        }
    }

    // Names aren't unique, so this can't use addOrReplaceTimeout().
    MessagePtr last;
    for (const auto &message : this->getMessageSnapshot())
    {
        if (message->userID == authorID &&
            !message->flags.hasAny(MessageFlag::System, MessageFlag::Disabled))
        {
            message->flags.set(MessageFlag::Disabled,
                               MessageFlag::InvalidReplyTarget);
            last = message;
        }
    }
    if (last && !getSettings()->hideModerationActions)
    {
        this->addMessage(
            YouTubeMessageBuilder::makeAuthorRemovedMessage(this, *last),
            MessageContext::Original);
    }
}

bool YouTubeChannel::rememberID(const QString &messageID)
{
    if (!this->seenIDs_.insert(messageID).second)
    {
        return false;
    }

    if (this->seenIDOrder_.size() < MAX_SEEN_IDS)
    {
        this->seenIDOrder_.emplace_back(messageID);
        return true;
    }

    // Overwrite the oldest ID
    this->seenIDs_.erase(
        std::exchange(this->seenIDOrder_[this->nextSeenID_], messageID));
    this->nextSeenID_ = (this->nextSeenID_ + 1) % MAX_SEEN_IDS;
    return true;
}

//
// Sending
//

bool YouTubeChannel::canSendMessage() const
{
    return this->streamData_.isLive && this->chatConnected_ &&
           getApp()->getAccounts()->youtube.isLoggedIn();
}

QString YouTubeChannel::sendUnavailableReason() const
{
    if (!getApp()->getAccounts()->youtube.isLoggedIn())
    {
        return u"you're not logged in to YouTube"_s;
    }
    if (!this->streamData_.isLive)
    {
        return u"the channel is offline"_s;
    }
    return u"the chat is not connected"_s;
}

void YouTubeChannel::sendMessage(const QString &message)
{
    if (!getApp()->getAccounts()->youtube.isLoggedIn())
    {
        this->addLoginMessage(
            u"You need to log in to send messages. You can link your YouTube "
            u"account"_s);
        return;
    }

    const auto prepared = this->replaceShortCodes(message.simplified());
    if (prepared.isEmpty())
    {
        return;
    }

    if (!this->canSendMessage())
    {
        this->addSystemMessage(
            u"Your message was not sent, because there's no active YouTube chat."_s);
        return;
    }

    // YouTube counts characters. Some of them (like emoji) use two code units.
    const auto length = prepared.toUcs4().size();
    if (length > YouTubeApi::MAX_MESSAGE_LENGTH)
    {
        this->addSystemMessage(
            u"Your message was not sent, because it's too long for YouTube (" %
            QString::number(length) % '/' %
            QString::number(YouTubeApi::MAX_MESSAGE_LENGTH) % u" characters).");
        return;
    }

    this->pendingMessages_.emplace_back(prepared);
    this->sendNextMessage();
}

void YouTubeChannel::sendNextMessage()
{
    if (this->isSending_ || this->pendingMessages_.empty())
    {
        return;
    }
    if (!this->streamData_.isLive)
    {
        // The stream ended while the messages were waiting.
        this->pendingMessages_.clear();
        this->addSystemMessage(
            u"Failed to send message to YouTube: The live chat has ended."_s);
        return;
    }

    this->isSending_ = true;
    const auto account = getApp()->getAccounts()->youtube.current();

    if (this->liveChatVideoID_ != this->streamData_.videoID ||
        this->liveChatID_.isEmpty())
    {
        YouTubeApi::getLiveChatID(
            account, this->streamData_.videoID,
            [weak = this->weakFromThis(), videoID = this->streamData_.videoID](
                const ExpectedStr<QString> &res) {
                auto self = weak.lock();
                if (!self)
                {
                    return;
                }
                self->isSending_ = false;
                if (!res)
                {
                    self->pendingMessages_.clear();
                    self->addSystemMessage(
                        u"Failed to send message to YouTube: " % res.error());
                    return;
                }
                self->liveChatID_ = *res;
                self->liveChatVideoID_ = videoID;
                self->sendNextMessage();
            });
        return;
    }

    const auto message = std::move(this->pendingMessages_.front());
    this->pendingMessages_.pop_front();

    // There's no local echo. We'll get the message in the next poll.
    YouTubeApi::sendMessage(
        account, this->liveChatID_, message,
        [weak = this->weakFromThis()](const ExpectedStr<void> &res) {
            auto self = weak.lock();
            if (!self)
            {
                return;
            }
            self->isSending_ = false;
            if (!res)
            {
                self->addSystemMessage(u"Failed to send message to YouTube: " %
                                       res.error());
                self->sendNextMessage();
                return;
            }

            // Show the message sooner if we're waiting for the next poll.
            self->pollDelay_ = MIN_POLL_DELAY;
            if (self->nextStep_ == Step::Poll && self->timer_.isActive() &&
                self->timer_.remainingTimeAsDuration() > 1s)
            {
                self->schedule(Step::Poll, 1s);
            }
            self->sendNextMessage();
        });
}

QString YouTubeChannel::replaceShortCodes(const QString &text) const
{
    const auto emotes = this->youtubeEmotes_.get();
    const auto *emojis = getApp()->getEmotes()->getEmojis();

    QStringList words = text.split(' ');
    for (auto &word : words)
    {
        if (!findEmote(emotes, EmoteNameView{word}))
        {
            word = emojis->replaceShortCodes(word);
        }
    }
    return words.join(' ');
}

void YouTubeChannel::addLoginMessage(const QString &text)
{
    MessageBuilder builder;
    builder->flags.set(MessageFlag::System,
                       MessageFlag::DoNotTriggerNotification);
    builder->platform = MessagePlatform::YouTube;

    const auto linkText = u"in the settings."_s;
    builder.emplace<TimestampElement>();
    builder.emplace<TextElement>(text, MessageElementFlag::Text,
                                 MessageColor::System);
    builder
        .emplace<TextElement>(linkText, MessageElementFlag::Text,
                              MessageColor::Link)
        ->setLink({Link::OpenAccountsPage, {}});
    builder->messageText = text % ' ' % linkText;
    builder->searchText = builder->messageText;

    this->addMessage(builder.release(), MessageContext::Original);
}

//
// Emotes
//

std::shared_ptr<const EmoteMap> YouTubeChannel::seventvEmotes() const
{
    return this->seventvEmotes_.get();
}

EmotePtr YouTubeChannel::seventvEmote(EmoteNameView name) const
{
    return findEmote(this->seventvEmotes_.get(), name);
}

std::shared_ptr<const EmoteMap> YouTubeChannel::bttvEmotes() const
{
    return this->bttvEmotes_.get();
}

EmotePtr YouTubeChannel::bttvEmote(EmoteNameView name) const
{
    return findEmote(this->bttvEmotes_.get(), name);
}

std::shared_ptr<const EmoteMap> YouTubeChannel::youtubeEmotes() const
{
    return this->youtubeEmotes_.get();
}

EmotePtr YouTubeChannel::getOrAddEmoji(const youtube::Emoji &emoji)
{
    const EmoteName name{emoji.shortcut};
    const auto emotes = this->youtubeEmotes_.get();
    if (auto it = emotes->find(name);
        it != emotes->end() && it->second->id.string == emoji.id)
    {
        return it->second;
    }

    constexpr int size = 24;
    ImageSet images =
        emoji.url2x.isEmpty()
            ? ImageSet{Image::fromAutoscaledUrl({emoji.url}, size)}
            : ImageSet{
                  Image::fromUrl({emoji.url}, 1.0, {size, size}),
                  Image::fromUrl({emoji.url2x}, 0.5, {size * 2, size * 2}),
              };
    auto emote = std::make_shared<const Emote>(Emote{
        .name = name,
        .images = std::move(images),
        .tooltip =
            Tooltip{emoji.shortcut.toHtmlEscaped() % u"<br>YouTube Emoji"},
        .homePage = Url{},
        .id = EmoteId{emoji.id},
    });

    if (!emoji.shortcut.isEmpty())
    {
        auto updated = std::make_shared<EmoteMap>(*emotes);
        (*updated)[name] = emote;
        this->youtubeEmotes_.set(std::move(updated));
    }
    return emote;
}

void YouTubeChannel::reloadEmotes(bool manualRefresh)
{
    if (this->channelID_.isEmpty())
    {
        return;
    }
    this->loadSeventvEmotes(manualRefresh);
    this->loadBttvEmotes(manualRefresh);
}

void YouTubeChannel::loadSeventvEmotes(bool manualRefresh)
{
    if (!getSettings()->enableSevenTVChannelEmotes)
    {
        this->seventvEmotes_.set(EMPTY_EMOTE_MAP);
        return;
    }
    auto *api = getApp()->getSeventvAPI();
    if (!api)
    {
        return;
    }

    const auto cacheKey = QString(u"youtube." % this->channelID_);
    const auto parse = [](const QJsonObject &json) {
        return std::make_shared<const EmoteMap>(seventv::detail::parseEmotes(
            json["emote_set"_L1].toObject()["emotes"_L1].toArray(),
            SeventvEmoteSetKind::Channel));
    };

    if (!manualRefresh)
    {
        readProviderEmotesCache(
            cacheKey, u"seventv"_s, [this, parse](const auto &jsonDoc) {
                this->seventvEmotes_.set(parse(jsonDoc.object()));
            });
    }

    api->getUserByYouTubeID(
        this->channelID_,
        [weak = this->weakFromThis(), cacheKey, parse, manualRefresh](
            const QJsonObject &json, const QByteArray &raw) {
            auto self = weak.lock();
            if (!self)
            {
                return;
            }
            writeProviderEmotesCache(cacheKey, u"seventv"_s, raw);
            self->seventvEmotes_.set(parse(json));
            if (manualRefresh)
            {
                self->addSystemMessage(u"7TV channel emotes reloaded."_s);
            }
        },
        [weak = this->weakFromThis(),
         manualRefresh](const NetworkResult &result) {
            auto self = weak.lock();
            if (!self)
            {
                return;
            }
            if (result.status() == 404)
            {
                // The channel isn't connected to 7TV.
                self->seventvEmotes_.set(EMPTY_EMOTE_MAP);
                if (manualRefresh)
                {
                    self->addSystemMessage(
                        u"This channel has no 7TV channel emotes."_s);
                }
                return;
            }
            qCWarning(chatterinoSeventv)
                << *self << "Failed to load emotes:" << result.formatError();
            if (manualRefresh)
            {
                self->addSystemMessage(
                    u"Failed to fetch 7TV channel emotes. (Error: " %
                    result.formatError() % ')');
            }
        });
}

void YouTubeChannel::loadBttvEmotes(bool manualRefresh)
{
    if (!getSettings()->enableBTTVChannelEmotes)
    {
        this->bttvEmotes_.set(EMPTY_EMOTE_MAP);
        return;
    }

    const auto cacheKey = QString(u"youtube." % this->channelID_);
    if (!manualRefresh)
    {
        readProviderEmotesCache(
            cacheKey, u"betterttv"_s, [this](const auto &jsonDoc) {
                this->bttvEmotes_.set(std::make_shared<const EmoteMap>(
                    bttv::detail::parseChannelEmotes(jsonDoc.object(),
                                                     this->getDisplayName())));
            });
    }

    // BttvEmotes::loadChannel() only supports Twitch.
    NetworkRequest(QUrl(u"https://api.betterttv.net/3/cached/users/youtube/" %
                        this->channelID_))
        .timeout(20'000)
        .onSuccess([weak = this->weakFromThis(), cacheKey,
                    manualRefresh](const NetworkResult &result) {
            auto self = weak.lock();
            if (!self)
            {
                return;
            }
            writeProviderEmotesCache(cacheKey, u"betterttv"_s,
                                     result.getData());
            self->bttvEmotes_.set(std::make_shared<const EmoteMap>(
                bttv::detail::parseChannelEmotes(result.parseJson(),
                                                 self->getDisplayName())));
            if (manualRefresh)
            {
                self->addSystemMessage(u"BetterTTV channel emotes reloaded."_s);
            }
        })
        .onError([weak = this->weakFromThis(),
                  manualRefresh](const NetworkResult &result) {
            auto self = weak.lock();
            if (!self)
            {
                return;
            }
            if (result.status() == 404)
            {
                self->bttvEmotes_.set(EMPTY_EMOTE_MAP);
                if (manualRefresh)
                {
                    self->addSystemMessage(
                        u"This channel has no BetterTTV channel emotes."_s);
                }
                return;
            }
            qCWarning(chatterinoBttv)
                << *self << "Failed to load emotes:" << result.formatError();
            if (manualRefresh)
            {
                self->addSystemMessage(
                    u"Failed to fetch BetterTTV channel emotes. (Error: " %
                    result.formatError() % ')');
            }
        })
        .execute();
}

QDebug operator<<(QDebug dbg, const YouTubeChannel &chan)
{
    QDebugStateSaver s(dbg);
    dbg.nospace().noquote() << "[YouTubeChannel " << chan.getName() << ']';
    return dbg;
}

}  // namespace chatterino
