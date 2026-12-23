// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QString>

#include <memory>

namespace chatterino {

struct Emote;
using EmotePtr = std::shared_ptr<const Emote>;

class YouTubeBadges
{
public:
    static EmotePtr owner();
    static EmotePtr moderator();
    static EmotePtr verified();

    /// The badge for members of a channel. These are different for each channel
    /// and duration.
    static EmotePtr member(const QString &url, const QString &tooltip);
};

}  // namespace chatterino
