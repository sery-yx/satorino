// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#include "controllers/badges/HiddenBadges.hpp"

#include "debug/AssertInGuiThread.hpp"
#include "messages/Message.hpp"
#include "singletons/Settings.hpp"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

#include <utility>

namespace chatterino::satorino {

namespace {

constexpr qsizetype MAX_USER_LENGTH = 100;
constexpr qsizetype MAX_BADGES = 100;

const QHash<QString, QStringList> &savedBadges()
{
    assertInGuiThread();

    static QString raw;
    static QHash<QString, QStringList> users;
    const auto current = getSettings()->satorinoHiddenBadges.getValue();
    if (raw != current)
    {
        raw = current;
        users.clear();
        const auto parsed = parseHiddenBadges(raw);
        for (const auto &entry : parsed)
        {
            users.insert(entry.user, entry.badges);
        }
    }
    return users;
}

}  // namespace

const QVector<BadgeType> &badgeTypes()
{
    using enum MessageElementFlag;
    static const QVector<BadgeType> types{
        {"authority", "Authority", "Staff, admin", BadgeGlobalAuthority, true},
        {"channel", "Channel", "Broadcaster, moderator, VIP",
         BadgeChannelAuthority, true},
        {"subscriber", "Subscriber", "Subscriber, founder", BadgeSubscription,
         true},
        {"predictions", "Predictions", "The outcome they predicted",
         BadgePredictions, true},
        {"vanity", "Vanity", "Prime, bits, sub gifter, event badges",
         BadgeVanity, true},
        {"shared", "Shared chat channel",
         "The channel a shared chat message comes from", BadgeSharedChannel,
         true},
        {"satorino", "Satorino", "", BadgeSatorino},
        {"moddex", "Moddex", "", BadgeModdex},
        {"cyextv", "cyex.tv", "", BadgeCyexTv},
        {"cyexdeck", "cyex deck", "", BadgeCyexDeck},
        {"chatterino", "Chatterino", "", BadgeChatterino},
        {"moltorino", "Moltorino", "", BadgeMoltorino},
        {"7tv", "7TV", "", BadgeSevenTV},
        {"bttv", "BetterTTV", "", BadgeBttv},
        {"ffz", "FrankerFaceZ", "", BadgeFfz},
        {"ffzap", "FFZ:AP", "", BadgeFfzAp},
        {"homies", "Homies Supporter", "", BadgeHomiesSupporter},
        {"homies-custom", "Homies Custom", "", BadgeHomiesCustom},
        {"folhinha", "Folhinha", "", BadgeFolhinha},
        {"dankchat", "DankChat", "", BadgeDankChat},
        {"chatsen", "Chatsen", "", BadgeChatsen},
        {"bluzyrino", "Bluzyrino", "", BadgeBluzyrino},
        {"jilchat", "JilChat", "", BadgeJilChat},
        {"badgehq", "BadgeHQ", "", BadgeBadgeHQ},
        {"limerino", "Limerino", "", BadgeLimerino},
    };
    return types;
}

QString badgeUserName(const QString &name)
{
    auto user = name.trimmed().toLower();
    if (user.startsWith(u'@'))
    {
        user = user.sliced(1).trimmed();
    }
    return user.size() <= MAX_USER_LENGTH ? user : QString{};
}

QVector<HiddenBadges> parseHiddenBadges(const QString &json)
{
    QVector<HiddenBadges> users;
    QSet<QString> seen;
    const auto array = QJsonDocument::fromJson(json.toUtf8()).array();
    for (const auto &value : array)
    {
        const auto obj = value.toObject();
        HiddenBadges entry{
            .user = badgeUserName(obj.value("user").toString()),
            .badges = {},
        };
        if (entry.user.isEmpty() || seen.contains(entry.user))
        {
            continue;
        }
        const auto badges = obj.value("badges").toArray();
        for (const auto &badge : badges)
        {
            const auto key = badge.toString();
            if (!key.isEmpty() && entry.badges.size() < MAX_BADGES)
            {
                entry.badges.push_back(key);
            }
        }
        entry.badges.removeDuplicates();
        seen.insert(entry.user);
        users.push_back(std::move(entry));
        if (users.size() >= MAX_HIDDEN_BADGE_USERS)
        {
            break;
        }
    }
    return users;
}

QString serializeHiddenBadges(const QVector<HiddenBadges> &users)
{
    if (users.isEmpty())
    {
        return {};
    }
    QJsonArray array;
    for (const auto &entry : users)
    {
        array.append(QJsonObject{
            {"user", entry.user},
            {"badges", QJsonArray::fromStringList(entry.badges)},
        });
    }
    return QString::fromUtf8(
        QJsonDocument(array).toJson(QJsonDocument::Compact));
}

MessageElementFlags withoutBadges(MessageElementFlags flags,
                                  const QStringList &badges)
{
    if (badges.contains(ALL_BADGES))
    {
        flags.unset(MessageElementFlag::Badges);
        return flags;
    }
    for (const auto &type : badgeTypes())
    {
        if (badges.contains(type.key))
        {
            flags.unset(type.flag);
        }
    }
    return flags;
}

MessageElementFlags visibleBadgeFlags(MessageElementFlags flags,
                                      const Message &message)
{
    if (!getSettings()->satorinoHiddenBadgesEnabled)
    {
        return flags;
    }
    const auto &users = savedBadges();
    if (users.isEmpty())
    {
        return flags;
    }
    // YouTube messages have a channel ID as their login name.
    const auto &name = message.platform == MessagePlatform::YouTube
                           ? message.displayName
                           : message.loginName;
    const auto it = users.constFind(badgeUserName(name));
    return it == users.constEnd() ? flags : withoutBadges(flags, *it);
}

}  // namespace chatterino::satorino
