// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#include "controllers/badges/HiddenBadges.hpp"
#include "Test.hpp"

#include <QSet>

using namespace chatterino;
using namespace chatterino::satorino;

using MEF = MessageElementFlag;

TEST(HiddenBadges, NormalizesNames)
{
    EXPECT_EQ(badgeUserName("  @SomeOne "), "someone");
    EXPECT_EQ(badgeUserName("Some One"), "some one");
    EXPECT_EQ(badgeUserName(" @ "), "");
    EXPECT_EQ(badgeUserName(QString(200, 'a')), "");
}

TEST(HiddenBadges, SavesAndLoads)
{
    const QVector<HiddenBadges> users{
        {.user = "one", .badges = {"moddex", "from-a-newer-version"}},
        {.user = "two", .badges = {}},
    };
    EXPECT_EQ(parseHiddenBadges(serializeHiddenBadges(users)), users);
    EXPECT_EQ(serializeHiddenBadges({}), "");
}

TEST(HiddenBadges, IgnoresInvalidEntries)
{
    EXPECT_TRUE(parseHiddenBadges("").isEmpty());
    EXPECT_TRUE(parseHiddenBadges("not json").isEmpty());
    const QVector<HiddenBadges> expected{
        {.user = "one", .badges = {"7tv"}},
    };
    EXPECT_EQ(parseHiddenBadges(R"([1, {"user":" "}, {"badges":["7tv"]},
                                    {"user":"@One","badges":["7tv","7tv",2]},
                                    {"user":"ONE","badges":["all"]}])"),
              expected);
}

TEST(HiddenBadges, OnlyRemovesChosenBadges)
{
    const MessageElementFlags flags{MEF::Text, MEF::Username, MEF::EmoteImage,
                                    MEF::BadgeModdex, MEF::BadgeSevenTV};
    EXPECT_EQ(withoutBadges(flags, {}), flags);
    EXPECT_EQ(withoutBadges(flags, {"unknown"}), flags);
    EXPECT_EQ(withoutBadges(flags, {"moddex"}),
              (MessageElementFlags{MEF::Text, MEF::Username, MEF::EmoteImage,
                                   MEF::BadgeSevenTV}));
    EXPECT_EQ(
        withoutBadges(flags, {"all"}),
        (MessageElementFlags{MEF::Text, MEF::Username, MEF::EmoteImage}));
}

TEST(HiddenBadges, ListsEveryBadgeTypeOnce)
{
    QSet<QString> keys;
    // Not used by any badge, they have one of the other Homies flags
    MessageElementFlags covered{MEF::BadgeHomies};
    for (const auto &type : badgeTypes())
    {
        EXPECT_FALSE(keys.contains(type.key));
        EXPECT_NE(type.key, ALL_BADGES);
        EXPECT_FALSE(covered.has(type.flag));
        keys.insert(type.key);
        covered.set(type.flag);
    }
    EXPECT_EQ(covered, MessageElementFlags{MEF::Badges});
}
