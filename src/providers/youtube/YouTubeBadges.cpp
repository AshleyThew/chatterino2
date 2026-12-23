// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/youtube/YouTubeBadges.hpp"

#include "debug/AssertInGuiThread.hpp"
#include "messages/Emote.hpp"
#include "messages/Image.hpp"
#include "util/QStringHash.hpp"  // IWYU pragma: keep

#include <boost/unordered/unordered_flat_map.hpp>
#include <QStringBuilder>

namespace {

using namespace chatterino;
using namespace Qt::Literals;

constexpr int BADGE_SIZE = 18;

EmotePtr makeResourceBadge(QStringView file, const QString &name)
{
    const QString base = u":/youtube/badges/" % file;
    return std::make_shared<const Emote>(Emote{
        .name = {name},
        .images =
            ImageSet{
                Image::fromUrl({base % u"-18.webp"}, 1.0,
                               {BADGE_SIZE, BADGE_SIZE}),
                Image::fromUrl({base % u"-36.webp"}, 0.5,
                               {BADGE_SIZE * 2, BADGE_SIZE * 2}),
            },
        .tooltip = Tooltip{name},
    });
}

}  // namespace

namespace chatterino {

EmotePtr YouTubeBadges::owner()
{
    static const EmotePtr badge = makeResourceBadge(u"owner", u"Owner"_s);
    return badge;
}

EmotePtr YouTubeBadges::moderator()
{
    static const EmotePtr badge =
        makeResourceBadge(u"moderator", u"Moderator"_s);
    return badge;
}

EmotePtr YouTubeBadges::verified()
{
    static const EmotePtr badge = makeResourceBadge(u"verified", u"Verified"_s);
    return badge;
}

EmotePtr YouTubeBadges::member(const QString &url, const QString &tooltip)
{
    assertInGuiThread();

    static boost::unordered_flat_map<QString, std::weak_ptr<const Emote>> cache;

    auto &cached = cache[url];
    if (auto badge = cached.lock(); badge && badge->tooltip.string == tooltip)
    {
        return badge;
    }

    auto badge = std::make_shared<const Emote>(Emote{
        .name = {tooltip},
        .images = ImageSet{Image::fromAutoscaledUrl({url}, BADGE_SIZE)},
        .tooltip = Tooltip{tooltip},
    });
    cached = badge;
    return badge;
}

}  // namespace chatterino
