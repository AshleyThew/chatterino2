// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/kick/KickAuthProxy.hpp"

// The CHATTERINO_KICK_* definitions are set in src/CMakeLists.txt (only for
// this file). Their defaults are in the root CMakeLists.txt.

namespace chatterino::kick {

AuthProxy buildAuthProxy()
{
    return {
        .baseURL = QStringLiteral(CHATTERINO_KICK_AUTH_PROXY_URL),
        .name = QStringLiteral(CHATTERINO_KICK_AUTH_PROXY_NAME),
        .clientID = QStringLiteral(CHATTERINO_KICK_CLIENT_ID),
    };
}

}  // namespace chatterino::kick
