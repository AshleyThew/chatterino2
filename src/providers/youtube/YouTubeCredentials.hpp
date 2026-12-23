// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QString>

namespace chatterino::youtube {

/// The credentials of the Google OAuth client.
///
/// Chatterino doesn't ship with any. They're provided by the user on the login
/// page or when building with `CHATTERINO_YOUTUBE_CLIENT_ID` and
/// `CHATTERINO_YOUTUBE_CLIENT_SECRET`.
struct ClientCredentials {
    QString clientID;
    /// Might be empty
    QString clientSecret;

    bool operator==(const ClientCredentials &other) const = default;
};

/// The credentials set when building. All fields might be empty.
ClientCredentials buildCredentials();

}  // namespace chatterino::youtube
