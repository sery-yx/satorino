// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#include "player/PlaylistRequest.hpp"

#include "Test.hpp"

using namespace chatterino;
using namespace Qt::Literals;

TEST(PlaylistRequest, ParseProxy)
{
    const auto plain = parsePlayerProxy(u" 192.0.2.1:3128 "_s);
    ASSERT_TRUE(plain.has_value());
    EXPECT_EQ(plain->type(), QNetworkProxy::HttpProxy);
    EXPECT_EQ(plain->hostName(), u"192.0.2.1"_s);
    EXPECT_EQ(plain->port(), 3128);
    EXPECT_TRUE(plain->user().isEmpty());

    const auto login =
        parsePlayerProxy(u"http://user:p%40ss@proxy.example.com:81"_s);
    ASSERT_TRUE(login.has_value());
    EXPECT_EQ(login->hostName(), u"proxy.example.com"_s);
    EXPECT_EQ(login->port(), 81);
    EXPECT_EQ(login->user(), u"user"_s);
    EXPECT_EQ(login->password(), u"p@ss"_s);

    const auto socks = parsePlayerProxy(u"SOCKS5://localhost"_s);
    ASSERT_TRUE(socks.has_value());
    EXPECT_EQ(socks->type(), QNetworkProxy::Socks5Proxy);
    EXPECT_EQ(socks->port(), 1080);
}

TEST(PlaylistRequest, PlaylistServer)
{
    const auto server = parsePlaylistServer(u" https://example.com/ "_s);
    ASSERT_TRUE(server.has_value());
    EXPECT_EQ(
        makePlaylistServerUrl(*server, u"forsen"_s, u"a=true&p=1"_s)
            .toEncoded(),
        QByteArray("https://example.com/playlist/"
                   "forsen.m3u8%3Fa%3Dtrue%26p%3D1"));

    // that's a server and not an HTTP proxy
    EXPECT_FALSE(parsePlayerProxy(u"https://example.com"_s).has_value());
    EXPECT_FALSE(parsePlaylistServer(u"example.com:80"_s).has_value());
    EXPECT_FALSE(parsePlaylistServer(u"http://example.com"_s).has_value());
    EXPECT_FALSE(parsePlaylistServer(u"https://"_s).has_value());
}

TEST(PlaylistRequest, Presets)
{
    ASSERT_FALSE(playerProxyPresets().empty());
    for (const auto &preset : playerProxyPresets())
    {
        EXPECT_FALSE(preset.name.isEmpty());
        EXPECT_NE(preset.address, PLAYER_PROXY_CUSTOM);
        EXPECT_TRUE(parsePlaylistServer(preset.address).has_value() ||
                    parsePlayerProxy(preset.address).has_value())
            << preset.address.toStdString();
    }
}

TEST(PlaylistRequest, ParseInvalidProxy)
{
    EXPECT_FALSE(parsePlayerProxy(u""_s).has_value());
    EXPECT_FALSE(parsePlayerProxy(u"  "_s).has_value());
    EXPECT_FALSE(parsePlayerProxy(u"http://"_s).has_value());
    EXPECT_FALSE(parsePlayerProxy(u"host:99999"_s).has_value());
    EXPECT_FALSE(parsePlayerProxy(u"ftp://host:21"_s).has_value());
}
