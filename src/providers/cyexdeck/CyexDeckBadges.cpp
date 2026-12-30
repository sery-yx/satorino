// SPDX-FileCopyrightText: 2026 seryxx
//
// SPDX-License-Identifier: MIT

#include "providers/cyexdeck/CyexDeckBadges.hpp"

#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "common/QLogging.hpp"
#include "messages/Image.hpp"
#include "singletons/Settings.hpp"

#include <QJsonArray>
#include <QUrl>

#include <algorithm>
#include <chrono>
#include <mutex>
#include <utility>

namespace {

using namespace chatterino;
using namespace Qt::Literals::StringLiterals;
using namespace std::chrono_literals;

constexpr int BADGE_SIZE = 18;
constexpr int NOT_MODIFIED = 304;
constexpr std::chrono::seconds REFRESH_INTERVAL = 15min;
constexpr std::chrono::seconds RETRY_DELAY = 1min;
constexpr std::chrono::seconds MAX_RETRY_DELAY = 24h;

std::chrono::seconds retryDelay(const QByteArray &retryAfter)
{
    bool ok = false;
    const std::chrono::seconds delay(retryAfter.trimmed().toInt(&ok));
    return ok ? std::clamp(delay, 1s, MAX_RETRY_DELAY) : RETRY_DELAY;
}

/// The picture at 1x, 2x and 4x. Without `animate`, animated ones are still.
ImageSet parseImages(const QJsonObject &image, bool animate)
{
    const auto useStill = !animate && image["animated"_L1].toBool();
    const auto files = image["files"_L1].toArray();

    const auto findImage = [&](int scale) {
        const auto size = BADGE_SIZE * scale;
        for (const auto value : files)
        {
            const auto file = value.toObject();
            const QUrl url(file["url"_L1].toString());
            if (file["width"_L1].toInt() == size &&
                file["is_static"_L1].toBool() == useStill &&
                url.scheme() == u"https")
            {
                return Image::fromUrl({url.toString(QUrl::FullyEncoded)},
                                      1.0 / scale, {size, size});
            }
        }
        return Image::getEmpty();
    };
    return {findImage(1), findImage(2), findImage(4)};
}

}  // namespace

namespace chatterino {

CyexDeckBadges::CyexDeckBadges(QString api)
    : api_(std::move(api))
    , catalog_{.path = u"/badges"_s, .key = u"badges"_s}
    , holders_{.path = u"/badges/users?platform=twitch"_s, .key = u"users"_s}
{
    this->refreshTimer_.setSingleShot(true);
    QObject::connect(&this->refreshTimer_, &QTimer::timeout, this,
                     &CyexDeckBadges::refresh);
}

void CyexDeckBadges::initialize()
{
    auto *settings = getSettings();
    settings->showBadgesCyexDeck.connect(
        [this] {
            this->refresh();
        },
        this->signalHolder_);
    settings->animateCyexDeckBadges.connect(
        [this] {
            this->rebuild();
        },
        this->signalHolder_, false);
}

std::vector<EmotePtr> CyexDeckBadges::getBadges(const QString &twitchId) const
{
    if (!getSettings()->showBadgesCyexDeck)
    {
        return {};
    }
    std::shared_lock lock(this->mutex_);
    const auto it = this->badges_.find(twitchId);
    return it == this->badges_.end() ? std::vector<EmotePtr>{} : it->second;
}

void CyexDeckBadges::refresh()
{
    if (!getSettings()->showBadgesCyexDeck)
    {
        this->refreshTimer_.stop();
        return;
    }
    this->refreshTimer_.start(REFRESH_INTERVAL);
    this->request(this->catalog_);
    this->request(this->holders_);
}

void CyexDeckBadges::request(List &list)
{
    NetworkRequest request(QUrl(this->api_ + list.path));
    if (!list.etag.isEmpty())
    {
        request = std::move(request).header("If-None-Match", list.etag);
    }
    std::move(request)
        .caller(this)
        .timeout(20'000)
        .onSuccess([this, &list](const auto &result) {
            if (result.status() == NOT_MODIFIED)
            {
                return;
            }
            auto json = result.parseJson();
            if (!json[list.key].isArray())
            {
                // This must not replace what is already loaded
                qCWarning(chatterinoCyexdeck)
                    << "Invalid response:" << list.path;
                this->refreshTimer_.start(RETRY_DELAY);
                return;
            }
            list.json = std::move(json);
            list.etag = result.etag();
            this->rebuild();
        })
        .onError([this, &list](const auto &result) {
            qCWarning(chatterinoCyexdeck)
                << "Request failed:" << list.path << result.formatError();
            this->refreshTimer_.start(retryDelay(result.retryAfter()));
        })
        .execute();
}

void CyexDeckBadges::rebuild()
{
    const bool animate = getSettings()->animateCyexDeckBadges;

    struct Kind {
        QString tooltip;
        ImageSet images;
    };
    std::unordered_map<QString, Kind> kinds;
    for (const auto value : this->catalog_.json["badges"_L1].toArray())
    {
        const auto kind = value.toObject();
        kinds.emplace(
            kind["id"_L1].toString(),
            Kind{
                .tooltip = kind["tooltip"_L1].toString(),
                .images = parseImages(kind["image"_L1].toObject(), animate),
            });
    }

    std::unordered_map<QString, std::vector<EmotePtr>> badges;
    for (const auto value : this->holders_.json["users"_L1].toArray())
    {
        const auto user = value.toObject();
        std::vector<EmotePtr> shown;
        for (const auto entry : user["badges"_L1].toArray())
        {
            const auto badge = entry.toObject();
            const auto id = badge["badge_id"_L1].toString();
            const auto kind = kinds.find(id);
            if (kind == kinds.end())
            {
                // It's new. The next refresh loads it.
                continue;
            }

            // Only custom badges have a picture for each user
            const auto ownImage = badge["image"_L1].toObject();
            auto images = ownImage.isEmpty() ? kind->second.images
                                             : parseImages(ownImage, animate);
            if (images.getImage1()->isEmpty())
            {
                continue;
            }

            auto tooltip = kind->second.tooltip.toHtmlEscaped();
            if (const auto number = badge["number"_L1].toInt(); number > 0)
            {
                tooltip += u" #" + QString::number(number);
            }
            shown.push_back(std::make_shared<const Emote>(Emote{
                .name = {u"cyex:" + id},
                .images = std::move(images),
                .tooltip = {tooltip},
                .homePage = {},
                .id = {id},
            }));
        }
        if (!shown.empty())
        {
            badges.emplace(user["platform_user_id"_L1].toString(),
                           std::move(shown));
        }
    }

    std::unique_lock lock(this->mutex_);
    this->badges_ = std::move(badges);
}

}  // namespace chatterino
