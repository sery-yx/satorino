// SPDX-FileCopyrightText: 2026 Satorino contributors
//
// SPDX-License-Identifier: MIT

#include "providers/moddex/ModdexRoster.hpp"

#include "common/Literals.hpp"
#include "messages/Image.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSize>
#include <QUrl>

#include <algorithm>
#include <memory>
#include <utility>

namespace chatterino::moddex {
namespace {

using namespace literals;

constexpr qsizetype MAX_ROSTER_BYTES = 8 * 1024 * 1024;
constexpr qsizetype MAX_BADGES = 1000;
constexpr size_t MAX_USERS = 200000;
constexpr QSize BADGE_SIZE(18, 18);

bool validSlug(const QString &slug)
{
    return !slug.isEmpty() && slug.size() <= 64;
}

bool validTwitchID(const QString &id)
{
    return !id.isEmpty() && id.size() <= 32 &&
           std::ranges::all_of(id, [](QChar c) {
               return c >= u'0' && c <= u'9';
           });
}

ImagePtr badgeImage(const QJsonObject &images, const QString &key, int scale)
{
    const auto address = images.value(key).toString();
    const QUrl url(address, QUrl::StrictMode);
    const auto host = url.host();
    if (address.size() > 2048 || !url.isValid() || url.scheme() != u"https"_s ||
        (host != u"moddex.tv"_s && !host.endsWith(u".moddex.tv"_s)) ||
        !url.userInfo().isEmpty())
    {
        return Image::getEmpty();
    }
    return Image::fromUrl(Url{address}, 1.0 / scale, BADGE_SIZE * scale);
}

EmotePtr makeBadge(const QString &slug, const QJsonObject &badge)
{
    const auto name = badge.value(u"name"_s).toString().trimmed();
    const auto images = badge.value(u"images"_s).toObject();
    auto image1 = badgeImage(images, u"1"_s, 1);
    if (name.isEmpty() || name.size() > 128 || image1 == Image::getEmpty())
    {
        return {};
    }

    return std::make_shared<const Emote>(Emote{
        .name = EmoteName{u"moddex:"_s + slug},
        .images = ImageSet{std::move(image1), badgeImage(images, u"2"_s, 2),
                           badgeImage(images, u"4"_s, 4)},
        .tooltip = Tooltip{name.toHtmlEscaped()},
        .homePage = Url{},
        .id = EmoteId{slug},
    });
}

}  // namespace

std::optional<Roster> parseRoster(const QByteArray &body)
{
    if (body.size() > MAX_ROSTER_BYTES)
    {
        return std::nullopt;
    }
    const auto document = QJsonDocument::fromJson(body);
    if (!document.isArray() || document.array().size() > MAX_BADGES)
    {
        return std::nullopt;
    }

    Roster roster;
    const auto badges = document.array();
    for (const auto &value : badges)
    {
        const auto badge = value.toObject();
        const auto slug = badge.value(u"slug"_s).toString();
        if (!validSlug(slug))
        {
            continue;
        }
        auto emote = makeBadge(slug, badge);
        if (!emote)
        {
            continue;
        }
        roster.badges.insert_or_assign(slug, std::move(emote));

        const auto users = badge.value(u"users"_s).toArray();
        for (const auto &user : users)
        {
            const auto id = user.toString();
            if (validTwitchID(id) && roster.users.size() < MAX_USERS)
            {
                roster.users.insert_or_assign(id, slug);
            }
        }
    }

    // Keep the previous roster if nothing in this one is usable
    if (!badges.isEmpty() && roster.badges.empty())
    {
        return std::nullopt;
    }
    return roster;
}

Frame parseFrame(const QByteArray &data)
{
    const auto root = QJsonDocument::fromJson(data).object();
    const auto op = root.value(u"op"_s).toString();
    const auto payload = root.value(u"d"_s).toObject();

    if (op == u"HELLO"_s)
    {
        return {.kind = Frame::Kind::Hello, .userID = {}, .slug = {}};
    }
    if (op == u"SUBSCRIBED"_s &&
        payload.value(u"topic"_s).toString() == u"chat_badges"_s)
    {
        return {.kind = Frame::Kind::Subscribed, .userID = {}, .slug = {}};
    }
    if (op == u"HEARTBEAT"_s)
    {
        return {.kind = Frame::Kind::Heartbeat, .userID = {}, .slug = {}};
    }
    if (op == u"DISPATCH"_s &&
        payload.value(u"type"_s).toString() == u"chat_badge.changed"_s)
    {
        const auto userID = payload.value(u"userId"_s).toString();
        const auto slugValue = payload.value(u"slug"_s);
        const auto slug = slugValue.toString();
        if (validTwitchID(userID) && (slugValue.isNull() || validSlug(slug)))
        {
            return {
                .kind = Frame::Kind::Changed,
                .userID = userID,
                .slug = slug,
            };
        }
    }
    return {};
}

}  // namespace chatterino::moddex
