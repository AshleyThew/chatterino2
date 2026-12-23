// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/youtube/YouTubeCredentials.hpp"

// These are set in src/CMakeLists.txt (only for this file).
#ifndef CHATTERINO_YOUTUBE_CLIENT_ID
#    define CHATTERINO_YOUTUBE_CLIENT_ID ""
#endif
#ifndef CHATTERINO_YOUTUBE_CLIENT_SECRET
#    define CHATTERINO_YOUTUBE_CLIENT_SECRET ""
#endif

namespace chatterino::youtube {

ClientCredentials buildCredentials()
{
    return {
        .clientID = QStringLiteral(CHATTERINO_YOUTUBE_CLIENT_ID),
        .clientSecret = QStringLiteral(CHATTERINO_YOUTUBE_CLIENT_SECRET),
    };
}

}  // namespace chatterino::youtube
