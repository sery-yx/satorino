// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "player/StreamFinder.hpp"

#include "common/network/NetworkResult.hpp"
#include "common/QLogging.hpp"
#include "player/PlaylistRequest.hpp"
#include "providers/kick/KickApi.hpp"
#include "providers/moltorino/MoltorinoAuth.hpp"
#include "providers/twitch/api/TwitchGql.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QRandomGenerator>
#include <QUrlQuery>

namespace {

using namespace chatterino;
using namespace Qt::Literals;

using Callback = std::function<void(StreamResult)>;

constexpr int TIMEOUT_MS = 10'000;
/// satorino: It's tried again without the proxy
constexpr int PROXY_TIMEOUT_MS = 5'000;

StreamError otherError(QString message)
{
    return {
        .kind = StreamError::Kind::Other,
        .message = std::move(message),
    };
}

StreamError offlineError()
{
    return {
        .kind = StreamError::Kind::Offline,
        .message = u"This channel is offline"_s,
    };
}

StreamError missingError()
{
    return {
        .kind = StreamError::Kind::Unavailable,
        .message = u"This channel doesn't exist"_s,
    };
}

void loadVariants(const QUrl &url, QObject *caller, Callback callback,
                  std::function<StreamError(const NetworkResult &)> parseError,
                  bool viaProxy = false)
{
    requestPlaylist(
        url, caller, viaProxy ? PROXY_TIMEOUT_MS : TIMEOUT_MS, viaProxy,
        [url, callback, viaProxy](const NetworkResult &result) {
            auto variants =
                parseHlsVariants(QString::fromUtf8(result.getData()), url);
            if (variants.empty())
            {
                callback(makeUnexpected(
                    otherError(u"This stream can't be played here"_s)));
                return;
            }
            for (auto &variant : variants)
            {
                variant.viaProxy = viaProxy;
            }
            callback(std::move(variants));
        },
        [callback, parseError = std::move(parseError)](
            const NetworkResult &result) {
            callback(makeUnexpected(parseError(result)));
        });
}

QUrlQuery makeTwitchQuery()
{
    QUrlQuery query;
    query.addQueryItem(u"allow_source"_s, u"true"_s);
    query.addQueryItem(u"allow_audio_only"_s, u"true"_s);
    // adds segments that are still being created, which lowers the delay
    query.addQueryItem(u"fast_bread"_s, u"true"_s);
    query.addQueryItem(u"player_backend"_s, u"mediaplayer"_s);
    query.addQueryItem(u"playlist_include_framerate"_s, u"true"_s);
    query.addQueryItem(u"supported_codecs"_s, u"h264"_s);
    query.addQueryItem(u"platform"_s, u"web"_s);
    query.addQueryItem(
        u"p"_s,
        QString::number(QRandomGenerator::global()->bounded(1'000'000)));
    return query;
}

/// satorino: Loads it through the user's proxy if there's one that works
void loadTwitchStream(const QString &login, const QUrl &url, QObject *caller,
                      const Callback &callback)
{
    auto parseError = [](const NetworkResult &result) {
        return parseTwitchStreamError(result.status().value_or(0),
                                      result.getData());
    };
    if (!shouldUsePlayerProxy())
    {
        loadVariants(url, caller, callback, parseError);
        return;
    }

    // these servers use their own access token, so they never get the user's
    const auto server = playerPlaylistServer();
    loadVariants(
        server ? makePlaylistServerUrl(
                     *server, login,
                     makeTwitchQuery().toString(QUrl::FullyEncoded))
               : url,
        caller,
        [url, caller, callback, parseError,
         isServer = server.has_value()](StreamResult result) {
            if (result || (!isServer &&
                           result.error().kind == StreamError::Kind::Offline))
            {
                callback(std::move(result));
                return;
            }
            playerProxyFailed();
            // the caller still exists if this is called
            loadVariants(url, caller, callback, parseError);
        },
        parseError, true);
}

/// @param path What to load, without the extension
QUrl makeTwitchUrl(const QString &path, const QString &token,
                   const QString &signature)
{
    // the token is JSON, so it can contain characters like '+'
    auto encode = [](const QString &value) {
        return QString::fromLatin1(QUrl::toPercentEncoding(value));
    };

    auto query = makeTwitchQuery();
    query.addQueryItem(u"sig"_s, encode(signature));
    query.addQueryItem(u"token"_s, encode(token));

    QUrl url(u"https://usher.ttvnw.net/"_s + path + u".m3u8"_s);
    url.setQuery(query);
    return url;
}

void findTwitchStream(const QString &login, const QString &oauthToken,
                      QObject *caller, const Callback &callback)
{
    const QPointer<QObject> guard(caller);

    TwitchGql::getPlaybackAccessToken(
        login, oauthToken,
        [login, guard,
         callback](const std::optional<GqlPlaybackAccessToken> &access) {
            if (guard.isNull())
            {
                return;
            }
            if (!access)
            {
                callback(makeUnexpected(missingError()));
                return;
            }
            loadTwitchStream(login,
                             makeTwitchUrl(u"api/v2/channel/hls/"_s + login,
                                           access->value, access->signature),
                             guard.data(), callback);
        },
        [login, oauthToken, guard, callback](const QString &error) {
            if (guard.isNull())
            {
                return;
            }
            if (!oauthToken.isEmpty())
            {
                // The login might've expired. Most streams don't need it.
                qCDebug(chatterinoPlayer)
                    << "Can't watch as the user, trying without:" << error;
                findTwitchStream(login, {}, guard.data(), callback);
                return;
            }
            callback(makeUnexpected(otherError(error)));
        });
}

void findTwitchRecording(const QString &login, const QString &oauthToken,
                         QObject *caller, const Callback &callback)
{
    const QPointer<QObject> guard(caller);

    TwitchGql::getLiveRecordingAccess(
        login, oauthToken,
        [guard, callback](const std::optional<GqlRecordingAccess> &access) {
            if (guard.isNull())
            {
                return;
            }
            if (!access)
            {
                callback(makeUnexpected(
                    otherError(u"This stream isn't being recorded"_s)));
                return;
            }
            loadVariants(
                makeTwitchUrl(u"vod/v2/"_s + access->videoID,
                              access->token.value, access->token.signature),
                guard.data(), callback, [](const NetworkResult &result) {
                    return otherError(u"Can't load the recording (%1)"_s.arg(
                        result.formatError()));
                });
        },
        [guard, callback](const QString &error) {
            if (!guard.isNull())
            {
                callback(makeUnexpected(otherError(error)));
            }
        });
}

void findKickStream(const QString &name, QObject *caller,
                    const Callback &callback)
{
    const QPointer<QObject> guard(caller);

    KickApi::privateLivestream(
        name, [guard, callback](const ExpectedStr<KickPrivateLivestream> &res) {
            if (guard.isNull())
            {
                return;
            }
            if (!res)
            {
                callback(makeUnexpected(res.error() == u"404"
                                            ? missingError()
                                            : otherError(res.error())));
                return;
            }
            if (res->playbackUrl.isEmpty())
            {
                callback(makeUnexpected(offlineError()));
                return;
            }
            loadVariants(QUrl(res->playbackUrl), guard.data(), callback,
                         [](const NetworkResult &result) {
                             if (result.status() == 404)
                             {
                                 return offlineError();
                             }
                             return otherError(u"Can't reach Kick (%1)"_s.arg(
                                 result.formatError()));
                         });
        });
}

}  // namespace

namespace chatterino {

void findStream(const PlayerChannel &channel, QObject *caller,
                std::function<void(StreamResult)> callback)
{
    switch (channel.platform())
    {
        case PlayerChannel::Platform::Twitch:
            findTwitchStream(channel.getName(),
                             MoltorinoAuth::resolveCurrentUserToken().token,
                             caller, callback);
            break;
        case PlayerChannel::Platform::Kick:
            findKickStream(channel.getName(), caller, callback);
            break;
    }
}

void findRecording(const PlayerChannel &channel, QObject *caller,
                   std::function<void(StreamResult)> callback)
{
    if (channel.platform() != PlayerChannel::Platform::Twitch)
    {
        callback(makeUnexpected(otherError(u"Only for Twitch"_s)));
        return;
    }

    // Most recordings are public. The login is only needed for the ones that
    // are for subscribers.
    const auto login = channel.getName();
    findTwitchRecording(
        login, {}, caller, [login, caller, callback](StreamResult result) {
            const auto token = MoltorinoAuth::resolveCurrentUserToken().token;
            if (result || token.isEmpty())
            {
                callback(std::move(result));
                return;
            }
            qCDebug(chatterinoPlayer)
                << "Can't watch the recording without a login:"
                << result.error().message;
            // the caller still exists if this is called
            findTwitchRecording(login, token, caller, callback);
        });
}

StreamError parseTwitchStreamError(int status, const QByteArray &body)
{
    if (status == 404)
    {
        return offlineError();
    }

    // [{"error": "...", "error_code": "unauthorized_entitlements", ...}]
    const auto code = QJsonDocument::fromJson(body)
                          .array()
                          .first()
                          .toObject()[u"error_code"_s]
                          .toString();
    if (code == u"unauthorized_entitlements")
    {
        return {
            .kind = StreamError::Kind::Unavailable,
            .message = u"Only subscribers can watch this stream"_s,
        };
    }
    if (code.contains(u"geoblock"))
    {
        return {
            .kind = StreamError::Kind::Unavailable,
            .message = u"This stream isn't available in your country"_s,
        };
    }
    if (status == 403)
    {
        return {
            .kind = StreamError::Kind::Unavailable,
            .message = u"Twitch doesn't let you watch this stream"_s,
        };
    }

    return otherError(status == 0 ? u"Can't reach Twitch"_s
                                  : u"Twitch sent an error (%1)"_s.arg(status));
}

}  // namespace chatterino
