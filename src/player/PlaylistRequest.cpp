// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#include "player/PlaylistRequest.hpp"

#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "common/QLogging.hpp"
#include "singletons/Settings.hpp"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QStringBuilder>

#include <algorithm>
#include <chrono>

namespace {

using namespace chatterino;
using namespace std::chrono_literals;
using namespace Qt::Literals;

constexpr auto PROXY_RETRY = 60s;

struct ProxyFailure {
    QString address;
    QElapsedTimer since;
};

ProxyFailure &lastFailure()
{
    static ProxyFailure failure;
    return failure;
}

QString proxyAddress()
{
    const auto choice = getSettings()->satorinoPlayerProxyChoice.getValue();
    if (choice == PLAYER_PROXY_CUSTOM)
    {
        return getSettings()->satorinoPlayerProxy.getValue().trimmed();
    }
    // one that was removed from the presets shouldn't be used anymore
    const auto &presets = playerProxyPresets();
    const bool exists = std::ranges::any_of(presets, [&](const auto &preset) {
        return preset.address == choice;
    });
    return exists ? choice : QString();
}

/// The app's shared one doesn't support a proxy for only some requests.
QNetworkAccessManager *proxyManager()
{
    static QPointer<QNetworkAccessManager> manager;
    if (manager.isNull())
    {
        manager = new QNetworkAccessManager(QCoreApplication::instance());
    }
    return manager;
}

}  // namespace

namespace chatterino {

std::optional<QNetworkProxy> parsePlayerProxy(const QString &address)
{
    auto text = address.trimmed();
    if (text.isEmpty())
    {
        return std::nullopt;
    }
    if (!text.contains(u"://"_s))
    {
        text.prepend(u"http://"_s);
    }

    const QUrl url(text);
    if (!url.isValid() || url.host().isEmpty())
    {
        return std::nullopt;
    }

    QNetworkProxy proxy;
    proxy.setHostName(url.host(QUrl::FullyEncoded));
    proxy.setUser(url.userName(QUrl::FullyDecoded));
    proxy.setPassword(url.password(QUrl::FullyDecoded));

    const auto scheme = url.scheme();
    if (scheme == u"socks5" || scheme == u"socks5h")
    {
        proxy.setType(QNetworkProxy::Socks5Proxy);
        proxy.setPort(static_cast<quint16>(url.port(1080)));
        return proxy;
    }
    if (scheme == u"http")
    {
        proxy.setType(QNetworkProxy::HttpProxy);
        proxy.setPort(static_cast<quint16>(url.port(8080)));
        return proxy;
    }
    return std::nullopt;
}

std::optional<QUrl> parsePlaylistServer(const QString &address)
{
    QUrl url(address.trimmed());
    if (!url.isValid() || url.scheme() != u"https" || url.host().isEmpty())
    {
        return std::nullopt;
    }
    url.setQuery(QString());
    url.setFragment(QString());
    return url;
}

QUrl makePlaylistServerUrl(const QUrl &server, const QString &login,
                           const QString &query)
{
    auto base = server.toString(QUrl::FullyEncoded);
    while (base.endsWith(u'/'))
    {
        base.chop(1);
    }
    // the parameters are a part of the path
    const auto path = QUrl::toPercentEncoding(login % u".m3u8?" % query);
    return QUrl(base % u"/playlist/" % QString::fromLatin1(path),
                QUrl::StrictMode);
}

std::optional<QUrl> playerPlaylistServer()
{
    return parsePlaylistServer(proxyAddress());
}

const std::vector<PlayerProxyPreset> &playerProxyPresets()
{
    // Only add servers that are open to other apps. The ones of TTV LOL PRO
    // (*.cdn-perfprod.com) aren't, their owners want to be asked first:
    // https://wiki.cdn-perfprod.com/must-read/faq
    static const std::vector<PlayerProxyPreset> presets{
        {u"Albania (twitch.nadeko.net)"_s, u"https://twitch.nadeko.net"_s},
        {u"Albania 2 (twitch-al.nadeko.net)"_s,
         u"https://twitch-al.nadeko.net"_s},
        {u"Kazakhstan (as.luminous.dev)"_s, u"https://as.luminous.dev"_s},
    };
    return presets;
}

PlayerProxyStatus playerProxyStatus()
{
    const auto address = proxyAddress();
    if (!getSettings()->satorinoPlayerBlockAds || address.isEmpty())
    {
        return PlayerProxyStatus::None;
    }
    if (!parsePlayerProxy(address) && !parsePlaylistServer(address))
    {
        return PlayerProxyStatus::Invalid;
    }

    const auto &failure = lastFailure();
    if (failure.since.isValid() && failure.address == address &&
        std::chrono::milliseconds(failure.since.elapsed()) < PROXY_RETRY)
    {
        return PlayerProxyStatus::Failed;
    }
    return PlayerProxyStatus::Ok;
}

bool shouldUsePlayerProxy()
{
    return playerProxyStatus() == PlayerProxyStatus::Ok;
}

void playerProxyFailed()
{
    // the address isn't logged, because it can contain a password
    qCDebug(chatterinoPlayer) << "The proxy failed, loading without it";
    auto &failure = lastFailure();
    failure.address = proxyAddress();
    failure.since.start();
}

void requestPlaylist(const QUrl &url, QObject *caller, int timeoutMs,
                     bool viaProxy, NetworkSuccessCallback onSuccess,
                     NetworkErrorCallback onError)
{
    const auto proxy =
        viaProxy ? parsePlayerProxy(proxyAddress()) : std::nullopt;
    if (!proxy)
    {
        NetworkRequest(url)
            .caller(caller)
            .timeout(timeoutMs)
            .followRedirects(true)
            .onSuccess(std::move(onSuccess))
            .onError(std::move(onError))
            .execute();
        return;
    }

    QNetworkRequest request(url);
    request.setTransferTimeout(timeoutMs);
    request.setHeader(QNetworkRequest::UserAgentHeader, u"satorino"_s);

    auto *manager = proxyManager();
    // requests keep the proxy that was set when they were created
    manager->setProxy(*proxy);
    auto *reply = manager->get(request);

    QObject::connect(
        reply, &QNetworkReply::finished, caller,
        [reply, onSuccess = std::move(onSuccess),
         onError = std::move(onError)] {
            const NetworkResult result(
                reply->error(),
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute),
                // it's closed after a timeout
                reply->isOpen() ? reply->readAll() : QByteArray());
            if (reply->error() == QNetworkReply::NoError)
            {
                onSuccess(result);
            }
            else
            {
                onError(result);
            }
        });
    QObject::connect(reply, &QNetworkReply::finished, reply,
                     &QObject::deleteLater);
}

}  // namespace chatterino
