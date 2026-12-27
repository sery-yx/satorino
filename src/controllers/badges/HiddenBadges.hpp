// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#pragma once

#include "messages/MessageElement.hpp"

#include <QString>
#include <QStringList>
#include <QStringView>
#include <QVector>

namespace chatterino {

struct Message;

}  // namespace chatterino

namespace chatterino::satorino {

/// Hides every badge, including types that are added later
constexpr QStringView ALL_BADGES = u"all";

constexpr qsizetype MAX_HIDDEN_BADGE_USERS = 500;

struct BadgeType {
    /// Saved in the settings, don't change
    QString key;
    QString name;
    QString examples;
    MessageElementFlag flag;
    /// From the platform itself, not from an extension or another app
    bool fromPlatform = false;
};

/// The badges to hide for one user
struct HiddenBadges {
    /// Normalized with badgeUserName
    QString user;
    /// Keys of badge types, or ALL_BADGES
    QStringList badges;

    bool operator==(const HiddenBadges &other) const = default;
};

const QVector<BadgeType> &badgeTypes();

/// Lowercase, without spaces around it or a leading @
QString badgeUserName(const QString &name);

/// Drops invalid and repeated users. Keeps unknown badge types, so that an
/// older version doesn't remove what a newer one saved.
QVector<HiddenBadges> parseHiddenBadges(const QString &json);
QString serializeHiddenBadges(const QVector<HiddenBadges> &users);

/// Removes the flags of the given badge types
MessageElementFlags withoutBadges(MessageElementFlags flags,
                                  const QStringList &badges);

/// Removes the badges that the user has hidden for this message's author
MessageElementFlags visibleBadgeFlags(MessageElementFlags flags,
                                      const Message &message);

}  // namespace chatterino::satorino
