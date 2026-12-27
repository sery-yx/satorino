// SPDX-FileCopyrightText: 2026 Satorino contributors
//
// SPDX-License-Identifier: MIT

#include "messages/Image.hpp"
#include "providers/moddex/ModdexBadgeElement.hpp"
#include "providers/moddex/ModdexRoster.hpp"
#include "Test.hpp"

#include <QImage>
#include <QPainter>

using namespace chatterino;

TEST(ModdexBadges, ReadsTheRoster)
{
    const auto roster = moddex::parseRoster(R"json([
        {
            "slug": "admin",
            "name": "moddex <admin>",
            "animated": false,
            "group": "admin",
            "images": {
                "1": "https://moddex.tv/badges/admin/1x.webp",
                "2": "https://moddex.tv/badges/admin/2x.webp",
                "4": "https://moddex.tv/badges/admin/4x.webp"
            },
            "holders": 3,
            "wearers": 2,
            "users": ["217986157", "48048659", "forsen", ""]
        },
        {
            "slug": "translator",
            "name": "moddex translator",
            "images": {"1": "https://moddex.tv/badges/translator/1x.webp"},
            "users": []
        }
    ])json");

    ASSERT_TRUE(roster);
    ASSERT_EQ(roster->badges.size(), 2U);
    ASSERT_EQ(roster->users.size(), 2U);
    EXPECT_EQ(roster->users.at("217986157"), "admin");
    EXPECT_EQ(roster->users.at("48048659"), "admin");

    const auto &admin = roster->badges.at("admin");
    EXPECT_EQ(admin->name.string, "moddex:admin");
    EXPECT_EQ(admin->tooltip.string, "moddex &lt;admin&gt;");
    EXPECT_EQ(admin->images.getImage1()->scale(), 1.0);
    EXPECT_EQ(admin->images.getImage2()->scale(), 0.5);
    EXPECT_EQ(admin->images.getImage3()->scale(), 0.25);
    EXPECT_EQ(admin->images.getImage3()->url().string,
              "https://moddex.tv/badges/admin/4x.webp");
    EXPECT_TRUE(roster->badges.at("translator")->images.getImage2()->isEmpty());
}

TEST(ModdexBadges, RejectsBrokenRostersAndForeignImages)
{
    EXPECT_FALSE(moddex::parseRoster("invalid"));
    EXPECT_FALSE(moddex::parseRoster("{}"));
    // The last working list is kept if nothing in the new one can be shown
    for (const auto *image :
         {"http://moddex.tv/a.webp", "https://moddex.tv.example.com/a.webp",
          "https://notmoddex.tv/a.webp", "https://user@moddex.tv/a.webp", ""})
    {
        const auto body = QStringLiteral(
                              R"([{"slug":"a","name":"a","images":{"1":"%1"},)"
                              R"("users":["1"]}])")
                              .arg(QString::fromLatin1(image));
        EXPECT_FALSE(moddex::parseRoster(body.toUtf8())) << image;
    }

    const auto empty = moddex::parseRoster("[]");
    ASSERT_TRUE(empty);
    EXPECT_TRUE(empty->badges.empty());
    EXPECT_TRUE(empty->users.empty());
}

TEST(ModdexBadges, FindsTheArtworkInsideTheBorder)
{
    QImage image(36, 36, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    EXPECT_EQ(moddex::artworkRect(image), QRectF(0, 0, 36, 36));

    {
        QPainter painter(&image);
        painter.fillRect(0, 0, 36, 36, QColor(0, 120, 255, 100));
        painter.fillRect(4, 4, 28, 28, QColor(0, 120, 255));
    }
    EXPECT_EQ(moddex::artworkRect(image), QRectF(4, 4, 28, 28));

    // something off center can't move or stretch the badge
    image.setPixelColor(10, 1, Qt::white);
    EXPECT_EQ(moddex::artworkRect(image), QRectF(1, 1, 34, 34));

    // small artwork isn't blown up
    image.fill(Qt::transparent);
    image.setPixelColor(18, 18, Qt::white);
    EXPECT_EQ(moddex::artworkRect(image), QRectF(4, 4, 28, 28));
}

TEST(ModdexBadges, ReadsSocketFrames)
{
    using Kind = moddex::Frame::Kind;

    EXPECT_EQ(moddex::parseFrame(
                  R"({"op":"HELLO","d":{"session":"a","heartbeatSeconds":30,)"
                  R"("topics":["chat_badges"]}})")
                  .kind,
              Kind::Hello);
    EXPECT_EQ(moddex::parseFrame(
                  R"({"op":"SUBSCRIBED","d":{"topic":"chat_badges"}})")
                  .kind,
              Kind::Subscribed);
    EXPECT_EQ(moddex::parseFrame(R"({"op":"HEARTBEAT","d":null})").kind,
              Kind::Heartbeat);

    const auto worn = moddex::parseFrame(
        R"({"op":"DISPATCH","d":{"type":"chat_badge.changed",)"
        R"("userId":"79144710","slug":"donator"}})");
    EXPECT_EQ(worn.kind, Kind::Changed);
    EXPECT_EQ(worn.userID, "79144710");
    EXPECT_EQ(worn.slug, "donator");

    const auto removed = moddex::parseFrame(
        R"({"op":"DISPATCH","d":{"type":"chat_badge.changed",)"
        R"("userId":"79144710","slug":null}})");
    EXPECT_EQ(removed.kind, Kind::Changed);
    EXPECT_EQ(removed.userID, "79144710");
    EXPECT_TRUE(removed.slug.isEmpty());
}

TEST(ModdexBadges, IgnoresOtherFrames)
{
    using Kind = moddex::Frame::Kind;

    for (const auto *data : {
             "",
             "[]",
             R"({"op":"ERROR","d":{"message":"unknown topic: chat"}})",
             R"({"op":"SUBSCRIBED","d":{"topic":"other"}})",
             R"({"op":"DISPATCH","d":{"type":"other","userId":"1"}})",
             // A missing slug isn't the same as null
             R"({"op":"DISPATCH","d":{"type":"chat_badge.changed","userId":"1"}})",
             R"({"op":"DISPATCH","d":{"type":"chat_badge.changed","userId":"1","slug":""}})",
             R"({"op":"DISPATCH","d":{"type":"chat_badge.changed","userId":"forsen","slug":"a"}})",
         })
    {
        EXPECT_EQ(moddex::parseFrame(data).kind, Kind::Other) << data;
    }
}
