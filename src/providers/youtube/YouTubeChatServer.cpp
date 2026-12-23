// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/youtube/YouTubeChatServer.hpp"

#include "messages/Message.hpp"
#include "messages/MessageBuilder.hpp"
#include "providers/youtube/YouTubeChannel.hpp"
#include "providers/youtube/YouTubeParser.hpp"

#include <boost/unordered/unordered_flat_map.hpp>

namespace chatterino {

YouTubeChatServer::YouTubeChatServer() = default;

YouTubeChatServer::~YouTubeChatServer() = default;

void YouTubeChatServer::initialize()
{
}

std::shared_ptr<Channel> YouTubeChatServer::getOrCreate(const QString &input)
{
    const auto parsed = youtube::parseChannelInput(input);
    if (!parsed)
    {
        auto channel =
            std::make_shared<Channel>(input.trimmed(), Channel::Type::YouTube);
        MessageBuilder builder(
            systemMessage,
            QStringLiteral("\"%1\" is not a YouTube channel. Use a handle "
                           "(@name), a channel ID, or the URL of a stream.")
                .arg(input.trimmed()));
        // The input might not be usable as a file name
        builder->flags.set(MessageFlag::DoNotLog);
        channel->addMessage(builder.release(), MessageContext::Original);
        return channel;
    }

    auto it = this->channels_.find(parsed->value);
    if (it != this->channels_.end())
    {
        if (auto existing = it->second.lock())
        {
            return existing;
        }
    }

    // Remove closed channels
    boost::unordered::erase_if(this->channels_, [](const auto &item) {
        return item.second.expired();
    });

    auto channel = std::make_shared<YouTubeChannel>(*parsed);
    this->channels_[parsed->value] = channel;
    channel->initialize();
    return channel;
}

}  // namespace chatterino
