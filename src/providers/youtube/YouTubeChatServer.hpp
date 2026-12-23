// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "util/QStringHash.hpp"  // IWYU pragma: keep

#include <boost/unordered/unordered_flat_map.hpp>
#include <QObject>
#include <QString>

#include <memory>

namespace chatterino {

class Channel;
class YouTubeChannel;

/// Keeps track of all open YouTube channels.
///
/// There's no shared connection. Every channel polls its own chat.
class YouTubeChatServer : public QObject
{
public:
    YouTubeChatServer();
    ~YouTubeChatServer() override;

    Q_DISABLE_COPY_MOVE(YouTubeChatServer)

    void initialize();

    /// Get or open a channel.
    /// @param input Anything accepted by youtube::parseChannelInput()
    std::shared_ptr<Channel> getOrCreate(const QString &input);

private:
    boost::unordered_flat_map<QString, std::weak_ptr<YouTubeChannel>> channels_;
};

}  // namespace chatterino
