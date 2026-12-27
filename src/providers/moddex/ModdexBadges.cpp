// SPDX-FileCopyrightText: 2026 Satorino contributors
//
// SPDX-License-Identifier: MIT

#include "providers/moddex/ModdexBadges.hpp"

#include "Application.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "common/QLogging.hpp"
#include "messages/Image.hpp"
#include "messages/MessageElement.hpp"
#include "singletons/Settings.hpp"
#include "singletons/WindowManager.hpp"

#include <QMetaObject>
#include <QRandomGenerator>
#include <QScopedPointer>
#include <QUrl>

#include <algorithm>
#include <functional>
#include <mutex>
#include <utility>

namespace chatterino {
namespace {

constexpr int MIN_RECONNECT_MS = 2000;
constexpr int MAX_RECONNECT_MS = 120000;
constexpr int CONNECT_TIMEOUT_MS = 30000;
constexpr int MIN_ROSTER_RETRY_MS = 30000;
constexpr int MAX_ROSTER_RETRY_MS = 600000;
constexpr qsizetype MAX_FRAME_BYTES = 64 * 1024;

/// Forwards everything to the GUI thread. An empty message means closed.
class Listener final : public WebSocketListener
{
public:
    explicit Listener(std::function<void(QByteArray)> notify)
        : notify_(std::move(notify))
    {
    }

    void onOpen() override
    {
    }

    void onBinaryMessage(QByteArray /*data*/) override
    {
    }

    void onTextMessage(QByteArray data) override
    {
        if (!data.isEmpty() && data.size() <= MAX_FRAME_BYTES)
        {
            this->post(std::move(data));
        }
    }

    void onClose(std::unique_ptr<WebSocketListener> /*self*/) override
    {
        this->post({});
    }

private:
    void post(QByteArray data)
    {
        QMetaObject::invokeMethod(
            this->dispatcher_.data(),
            [notify = this->notify_, data = std::move(data)] {
                notify(data);
            },
            Qt::QueuedConnection);
    }

    // Constructed on the GUI thread, so that's where the callbacks run
    QScopedPointer<QObject, QScopedPointerDeleteLater> dispatcher_{new QObject};
    std::function<void(QByteArray)> notify_;
};

}  // namespace

void ModdexBadges::initialize()
{
    this->rosterRetry_.setSingleShot(true);
    QObject::connect(&this->rosterRetry_, &QTimer::timeout, this, [this] {
        this->requestRoster();
    });

    this->reconnect_.setSingleShot(true);
    QObject::connect(&this->reconnect_, &QTimer::timeout, this, [this] {
        if (this->session_)
        {
            this->retrySocket();  // the subscription was never confirmed
            return;
        }
        this->connectSocket();
    });

    // Several changes can arrive at once
    this->layoutTimer_.setSingleShot(true);
    this->layoutTimer_.setInterval(250);
    QObject::connect(&this->layoutTimer_, &QTimer::timeout, this, [] {
        if (auto *app = tryGetApp(); app && !isAppAboutToQuit())
        {
            if (auto *windows = app->getWindows())
            {
                windows->layoutChannelViews();
            }
        }
    });

    getSettings()->showBadgesModdex.connect(
        [this](bool enabled, auto) {
            this->setEnabled(enabled && !getApp()->isTest());
        },
        this->connections_);
}

void ModdexBadges::setEnabled(bool enabled)
{
    if (this->enabled_ == enabled)
    {
        return;
    }
    this->enabled_ = enabled;

    if (enabled)
    {
        // The socket needs a moment, don't leave the first messages waiting
        this->requestRoster();
        this->connectSocket();
        return;
    }

    this->session_.reset();
    this->socket_.close();
    this->reconnect_.stop();
    this->reconnectMs_ = MIN_RECONNECT_MS;
    this->rosterRetry_.stop();
    this->rosterRetryMs_ = MIN_ROSTER_RETRY_MS;
    this->discardResponse_ = this->requestInFlight_;
    this->requestAgain_ = false;
    this->etag_.clear();
    this->changesInFlight_.clear();
    {
        std::unique_lock lock(this->mutex_);
        this->users_.clear();
    }
    ++this->revision_;
}

unsigned ModdexBadges::revision() const
{
    return this->revision_;
}

std::shared_ptr<BadgeElement> ModdexBadges::badgeFor(
    const QString &userID) const
{
    const auto user = this->users_.find(userID);
    if (user == this->users_.end())
    {
        return {};
    }
    const auto badge = this->badges_.find(user->second);
    return badge == this->badges_.end() ? nullptr : badge->second;
}

QString ModdexBadges::filterName(const QString &userID) const
{
    std::shared_lock lock(this->mutex_);
    const auto user = this->users_.find(userID);
    if (user == this->users_.end() || !this->badges_.contains(user->second))
    {
        return {};
    }
    return QStringLiteral("moddex:") + user->second;
}

void ModdexBadges::refresh()
{
    if (!this->enabled_ || isAppAboutToQuit())
    {
        return;
    }
    if (auto ticket = satorino::ReloadScope::track("Moddex"))
    {
        this->reloadTickets_.push_back(std::move(ticket));
    }
    for (const auto &[slug, badge] : this->badges_)
    {
        const auto emote = badge->getEmote();
        emote->images.getImage1()->retryIfFailed();
        emote->images.getImage2()->retryIfFailed();
        emote->images.getImage3()->retryIfFailed();
    }
    this->requestRoster();
}

void ModdexBadges::requestRoster()
{
    if (!this->enabled_ || isAppAboutToQuit())
    {
        return;
    }
    if (this->requestInFlight_)
    {
        // It might have been answered before whatever we were called for
        this->requestAgain_ = true;
        return;
    }

    this->rosterRetry_.stop();
    this->requestInFlight_ = true;
    this->requestAgain_ = false;
    this->changesInFlight_.clear();

    auto request =
        NetworkRequest("https://api.moddex.tv/v1/chat-badges")
            .header("Accept", "application/json")
            .attribute(QNetworkRequest::CacheLoadControlAttribute,
                       QNetworkRequest::AlwaysNetwork)
            .timeout(10000)
            .caller(this);
    if (!this->etag_.isEmpty())
    {
        request = std::move(request).header("If-None-Match", this->etag_);
    }
    const auto handle = [this](const NetworkResult &result) {
        this->handleResponse(result);
    };
    std::move(request).onSuccess(handle).onError(handle).execute();
}

void ModdexBadges::handleResponse(const NetworkResult &result)
{
    this->requestInFlight_ = false;
    const auto tickets = std::exchange(this->reloadTickets_, {});
    if (std::exchange(this->discardResponse_, false))
    {
        // Turned off while loading, and maybe on again
        this->requestRoster();
        return;
    }

    const auto status = result.status().value_or(0);
    bool ok = status == 304;
    if (status == 200 && result.error() == QNetworkReply::NoError)
    {
        if (auto roster = moddex::parseRoster(result.getData()))
        {
            // The next request has to return the whole list again if we know
            // something that this one doesn't.
            this->etag_ = this->changesInFlight_.empty() ? result.etag()
                                                         : QByteArray{};
            this->applyRoster(std::move(*roster));
            ok = true;
        }
    }
    if (!ok)
    {
        qCWarning(chatterinoApp) << "[moddex] Failed to load the chat badges:"
                                 << result.formatError();
        this->rosterFailed(result.retryAfter());
        return;
    }

    this->rosterRetryMs_ = MIN_ROSTER_RETRY_MS;
    for (const auto &ticket : tickets)
    {
        ticket->succeed();
    }
    if (this->requestAgain_)
    {
        this->requestRoster();
    }
}

void ModdexBadges::rosterFailed(const QByteArray &retryAfter)
{
    const auto wait = std::max(
        this->rosterRetryMs_, std::clamp(retryAfter.toInt(), 0, 3600) * 1000);
    this->rosterRetry_.start(wait + QRandomGenerator::global()->bounded(5000));
    this->rosterRetryMs_ =
        std::min(MAX_ROSTER_RETRY_MS, this->rosterRetryMs_ * 2);
}

void ModdexBadges::applyRoster(moddex::Roster roster)
{
    std::unordered_map<QString, std::shared_ptr<BadgeElement>> badges;
    for (const auto &[slug, emote] : roster.badges)
    {
        // Messages compare the pointer, so keep it if the badge is the same
        const auto old = this->badges_.find(slug);
        badges.emplace(slug, old != this->badges_.end() &&
                                     *old->second->getEmote() == *emote
                                 ? old->second
                                 : std::make_shared<BadgeElement>(
                                       emote, MessageElementFlag::BadgeModdex));
    }
    for (const auto &[userID, slug] : this->changesInFlight_)
    {
        if (slug.isEmpty())
        {
            roster.users.erase(userID);
        }
        else
        {
            roster.users.insert_or_assign(userID, slug);
        }
    }
    this->changesInFlight_.clear();

    if (badges == this->badges_ && roster.users == this->users_)
    {
        return;
    }
    {
        std::unique_lock lock(this->mutex_);
        this->badges_.swap(badges);
        this->users_.swap(roster.users);
    }
    this->badgesChanged();
}

void ModdexBadges::connectSocket()
{
    this->session_ = std::make_shared<Session>();
    auto listener = std::make_unique<Listener>(
        [this, session = std::weak_ptr<Session>(this->session_)](
            const QByteArray &data) {
            if (session.expired())
            {
                return;
            }
            if (data.isEmpty())
            {
                this->retrySocket();
                return;
            }
            this->handleFrame(moddex::parseFrame(data));
        });
    this->reconnect_.start(CONNECT_TIMEOUT_MS);
    this->socket_ = this->pool_.createSocket(
        WebSocketOptions{
            .url = QUrl(QStringLiteral("wss://ws.moddex.tv/")),
            .headers = {},
        },
        std::move(listener));
}

void ModdexBadges::retrySocket()
{
    this->session_.reset();
    this->socket_.close();
    this->reconnect_.start(this->reconnectMs_ +
                           QRandomGenerator::global()->bounded(1000));
    this->reconnectMs_ = std::min(MAX_RECONNECT_MS, this->reconnectMs_ * 2);
}

void ModdexBadges::handleFrame(const moddex::Frame &frame)
{
    using Kind = moddex::Frame::Kind;
    switch (frame.kind)
    {
        case Kind::Hello:
            this->socket_.sendText(
                R"({"op":"SUBSCRIBE","d":{"topic":"chat_badges"}})");
            break;

        case Kind::Subscribed:
            this->reconnect_.stop();
            // Changes from before this aren't sent again
            this->requestRoster();
            break;

        case Kind::Heartbeat:
            // Only a connection that lasts resets the delay
            this->reconnectMs_ = MIN_RECONNECT_MS;
            break;

        case Kind::Changed: {
            if (this->requestInFlight_)
            {
                this->changesInFlight_.insert_or_assign(frame.userID,
                                                        frame.slug);
            }
            // The tag stands for a list without this change. If the change is
            // undone while we're offline, we'd get a 304 and never notice.
            this->etag_.clear();
            {
                std::unique_lock lock(this->mutex_);
                if (frame.slug.isEmpty())
                {
                    this->users_.erase(frame.userID);
                }
                else
                {
                    this->users_.insert_or_assign(frame.userID, frame.slug);
                }
            }
            this->badgesChanged();
            if (!frame.slug.isEmpty() && !this->badges_.contains(frame.slug))
            {
                this->requestRoster();  // a new badge
            }
        }
        break;

        case Kind::Other:
            break;
    }
}

void ModdexBadges::badgesChanged()
{
    ++this->revision_;
    if (!this->layoutTimer_.isActive())
    {
        this->layoutTimer_.start();
    }
}

}  // namespace chatterino
