// SPDX-FileCopyrightText: 2026 seryxx
//
// SPDX-License-Identifier: MIT

#include "providers/cyexdeck/CyexDeckBadges.hpp"

#include "messages/Image.hpp"
#include "mocks/BaseApplication.hpp"
#include "Test.hpp"

#include <QEventLoop>
#include <QHash>
#include <QJsonDocument>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

#include <chrono>
#include <functional>

using namespace chatterino;
using namespace Qt::Literals::StringLiterals;
using namespace std::chrono_literals;

namespace {

/// Answers with an ETag, and with 304 if the client has the current one
class FakeApi
{
public:
    FakeApi()
    {
        QObject::connect(&this->server_, &QTcpServer::newConnection, [this] {
            auto *socket = this->server_.nextPendingConnection();
            QObject::connect(socket, &QTcpSocket::readyRead, socket,
                             [this, socket] {
                                 this->answer(socket);
                             });
        });
        this->server_.listen(QHostAddress::LocalHost);
    }

    QString url() const
    {
        return u"http://127.0.0.1:"_s +
               QString::number(this->server_.serverPort());
    }

    QByteArray catalog;
    QByteArray users;
    int requests = 0;
    int notModified = 0;

private:
    void answer(QTcpSocket *socket)
    {
        const auto request = socket->readAll();
        const auto path = request.split(' ').at(1);
        const auto &body = path == "/badges" ? this->catalog : this->users;
        EXPECT_TRUE(path == "/badges" ||
                    path == "/badges/users?platform=twitch");
        const auto etag = "W/\"" + QByteArray::number(qHash(body)) + '"';
        this->requests++;

        if (request.contains(etag))
        {
            this->notModified++;
            socket->write("HTTP/1.1 304 Not Modified\r\n"
                          "Connection: close\r\n\r\n");
        }
        else
        {
            socket->write(
                "HTTP/1.1 200 OK\r\nConnection: close\r\nETag: " + etag +
                "\r\nContent-Length: " + QByteArray::number(body.size()) +
                "\r\n\r\n" + body);
        }
        socket->disconnectFromHost();
    }

    QTcpServer server_;
};

bool waitFor(const std::function<bool()> &condition,
             std::chrono::milliseconds limit = 5s)
{
    QEventLoop loop;
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if (condition())
        {
            loop.exit(1);
        }
    });
    poll.start(5ms);
    QTimer::singleShot(limit, &loop, [&] {
        loop.exit(0);
    });
    return loop.exec() == 1;
}

/// The files of a picture at 18, 36, 72 and 128 px
QByteArray image(const QByteArray &name, bool animated)
{
    QByteArrayList files;
    for (const auto *size : {"18", "36", "72", "128"})
    {
        const auto add = [&](const QByteArray &format, bool isStatic) {
            files.append(R"({"width": )" + QByteArray(size) +
                         R"(, "is_static": )" + (isStatic ? "true" : "false") +
                         R"(, "url": "https://api.cyex.app/)" + name + '/' +
                         size + '.' + format + R"(?v=1"})");
        };
        if (animated)
        {
            add("webp", false);
        }
        add("png", animated);
    }
    return R"({"animated": )" + QByteArray(animated ? "true" : "false") +
           R"(, "files": [)" + files.join(',') + "]}";
}

QByteArray catalog()
{
    return R"({"badges": [
        {"id": "founder", "name": "f", "tooltip": "cyex <founder>",
         "image": )" +
           image("founder", true) + R"(},
        {"id": "custom", "name": "c", "tooltip": "cyex Plus", "image": null}
    ]})";
}

QByteArray users()
{
    return R"({"users": [
        {"platform_user_id": "1", "badges": [
            {"badge_id": "founder", "number": 37, "image": null},
            {"badge_id": "custom", "number": null, "image": )" +
           image("own", false) + R"(}]},
        {"platform_user_id": "2", "badges": [
            {"badge_id": "founder", "number": null, "image": null},
            {"badge_id": "custom", "number": null, "image": null},
            {"badge_id": "unknown", "number": null, "image": null}]}
    ]})";
}

class CyexDeckBadgesTest : public ::testing::Test
{
protected:
    CyexDeckBadgesTest()
        : app(u"{}"_s)
        , badges(api.url())
    {
        this->api.catalog = catalog();
        this->api.users = users();
    }

    bool waitForBadges()
    {
        return waitFor([&] {
            return this->badges.getBadges(u"1"_s).size() == 2;
        });
    }

    mock::BaseApplication app;
    FakeApi api;
    CyexDeckBadges badges;
};

QString url(const ImagePtr &image)
{
    return image->url().string;
}

}  // namespace

TEST_F(CyexDeckBadgesTest, ShowsBadgesInOrder)
{
    this->badges.initialize();
    ASSERT_TRUE(this->waitForBadges());

    const auto shown = this->badges.getBadges(u"1"_s);
    EXPECT_EQ(shown[0]->name.string, u"cyex:founder");
    EXPECT_EQ(shown[0]->tooltip.string, u"cyex &lt;founder&gt; #37");
    EXPECT_EQ(url(shown[0]->images.getImage1()),
              u"https://api.cyex.app/founder/18.webp?v=1");
    EXPECT_EQ(url(shown[0]->images.getImage2()),
              u"https://api.cyex.app/founder/36.webp?v=1");
    EXPECT_EQ(url(shown[0]->images.getImage3()),
              u"https://api.cyex.app/founder/72.webp?v=1");
    EXPECT_EQ(shown[0]->images.getImage3()->scale(), 0.25);

    // Everyone with a custom badge has their own picture
    EXPECT_EQ(shown[1]->name.string, u"cyex:custom");
    EXPECT_EQ(shown[1]->tooltip.string, u"cyex Plus");
    EXPECT_EQ(url(shown[1]->images.getImage1()),
              u"https://api.cyex.app/own/18.png?v=1");

    // Badges without a picture and unknown ones are left out
    const auto other = this->badges.getBadges(u"2"_s);
    ASSERT_EQ(other.size(), 1);
    EXPECT_EQ(other[0]->tooltip.string, u"cyex &lt;founder&gt;");
    EXPECT_TRUE(this->badges.getBadges(u"3"_s).empty());
}

TEST_F(CyexDeckBadgesTest, StillPictures)
{
    getSettings()->animateCyexDeckBadges = false;
    this->badges.initialize();
    ASSERT_TRUE(this->waitForBadges());
    const auto founder = [&] {
        return url(this->badges.getBadges(u"1"_s).front()->images.getImage1());
    };
    EXPECT_EQ(founder(), u"https://api.cyex.app/founder/18.png?v=1");
    EXPECT_EQ(url(this->badges.getBadges(u"1"_s)[1]->images.getImage1()),
              u"https://api.cyex.app/own/18.png?v=1");

    // This doesn't need another request
    getSettings()->animateCyexDeckBadges = true;
    EXPECT_EQ(founder(), u"https://api.cyex.app/founder/18.webp?v=1");
    EXPECT_EQ(this->api.requests, 2);
}

TEST_F(CyexDeckBadgesTest, NothingIsRequestedWhileOff)
{
    getSettings()->showBadgesCyexDeck = false;
    this->badges.initialize();
    EXPECT_FALSE(waitFor(
        [&] {
            return this->api.requests > 0;
        },
        500ms));

    getSettings()->showBadgesCyexDeck = true;
    ASSERT_TRUE(this->waitForBadges());
    getSettings()->showBadgesCyexDeck = false;
    EXPECT_TRUE(this->badges.getBadges(u"1"_s).empty());
}

TEST_F(CyexDeckBadgesTest, RefreshesWithEtag)
{
    const auto refresh = [] {
        getSettings()->showBadgesCyexDeck = false;
        getSettings()->showBadgesCyexDeck = true;
    };
    this->badges.initialize();
    ASSERT_TRUE(this->waitForBadges());

    refresh();
    ASSERT_TRUE(waitFor([&] {
        return this->api.notModified == 2;
    }));
    EXPECT_EQ(this->badges.getBadges(u"1"_s).size(), 2);

    // An invalid answer doesn't replace anything
    this->api.users = "<html>";
    refresh();
    ASSERT_TRUE(waitFor([&] {
        return this->api.requests == 6;
    }));
    EXPECT_FALSE(waitFor(
        [&] {
            return this->badges.getBadges(u"1"_s).empty();
        },
        200ms));

    // Someone who is gone from the list has no badges any more
    this->api.users = R"({"users": []})";
    refresh();
    EXPECT_TRUE(waitFor([&] {
        return this->badges.getBadges(u"1"_s).empty();
    }));
}
