// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "util/MultiChannel.hpp"

#include <QString>

#include <span>
#include <vector>

namespace chatterino {

class AccountController;

/// The channel of an account the user is logged in with
struct MyChannel {
    MultiChannel::Platform platform = MultiChannel::Platform::Twitch;
    /// The name used to open the channel. On YouTube, this is the channel ID.
    QString name;
    /// The name shown to the user
    QString label;
    /// Another name of the channel (the handle on YouTube). Might be empty.
    QString alias;

    MultiChannel::Spec spec() const;

    /// Returns true if `spec` is this channel (by name or by alias).
    bool matches(const MultiChannel::Spec &spec) const;
};

/// The channels of all accounts (not only the current ones), grouped by
/// platform. Anonymous accounts aren't included.
std::vector<MyChannel> myChannels(const AccountController &accounts);

/// Like MultiChannel::Spec::isSameChannel(), but this also knows that the handle
/// and the ID of a channel in `mine` are the same channel.
bool isSameChannel(std::span<const MyChannel> mine,
                   const MultiChannel::Spec &lhs,
                   const MultiChannel::Spec &rhs);

}  // namespace chatterino
