// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QString>

namespace chatterino::kick {

/// A server that adds the client secret to Kick's token requests.
///
/// See `tools/kick-auth-proxy` for how to host one.
struct AuthProxy {
    /// Without a trailing slash
    QString baseURL;
    /// Shown to the user
    QString name;
    /// The client ID of the Kick app whose secret the proxy has
    QString clientID;
};

/// The proxy offered on the login page.
///
/// Set when building with `CHATTERINO_KICK_AUTH_PROXY_URL`,
/// `CHATTERINO_KICK_AUTH_PROXY_NAME`, and `CHATTERINO_KICK_CLIENT_ID`.
AuthProxy buildAuthProxy();

}  // namespace chatterino::kick
