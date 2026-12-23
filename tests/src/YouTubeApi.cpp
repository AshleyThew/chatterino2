// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/youtube/YouTubeApi.hpp"

#include "Test.hpp"

#include <QByteArray>
#include <QDateTime>
#include <QJsonValue>
#include <QString>

using namespace chatterino;
using namespace Qt::Literals;

TEST(YouTubeApi, encodeForm)
{
    ASSERT_EQ(YouTubeApi::encodeForm({}), QByteArray());

    const auto encoded = YouTubeApi::encodeForm({
        {u"code"_s, u"4/0A+b=c&d"_s},
        {u"redirect_uri"_s, u"http://127.0.0.1:1234"_s},
    });
    ASSERT_EQ(encoded, "code=4%2F0A%2Bb%3Dc%26d&"
                       "redirect_uri=http%3A%2F%2F127.0.0.1%3A1234"_ba);
}

TEST(YouTubeApi, expiryFromNow)
{
    const auto now = QDateTime::currentDateTimeUtc();
    const auto expiry = YouTubeApi::expiryFromNow(QJsonValue(3600));
    ASSERT_GE(now.secsTo(expiry), 3595);
    ASSERT_LE(now.secsTo(expiry), 3605);
}

TEST(YouTubeApi, formatError)
{
    // Not JSON
    ASSERT_EQ(YouTubeApi::formatError("<html>", u"fallback"_s), u"fallback"_s);
    ASSERT_EQ(YouTubeApi::formatError("", u"fallback"_s), u"fallback"_s);

    // A known reason is described by us
    const QByteArray ended = R"json({
        "error": {
            "code": 403,
            "message": "original message",
            "errors": [{"reason": "liveChatDisabled"}]
        }
    })json";
    ASSERT_EQ(YouTubeApi::formatError(ended, u"fallback"_s),
              u"The live chat is disabled. (liveChatDisabled)"_s);

    // Otherwise, the message is used
    const QByteArray unknown = R"json({
        "error": {
            "code": 400,
            "message": "Some message",
            "errors": [{"reason": "somethingElse"}]
        }
    })json";
    ASSERT_TRUE(YouTubeApi::formatError(unknown, u"fallback"_s)
                    .contains(u"Some message"_s));
}
