// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#pragma once

#include "common/network/NetworkCommon.hpp"

#include <QNetworkProxy>
#include <QString>
#include <QUrl>

#include <cstdint>
#include <optional>
#include <vector>

class QObject;

namespace chatterino {

/// Parses "host:port", "http://user:password@host:port" or
/// "socks5://host:port".
std::optional<QNetworkProxy> parsePlayerProxy(const QString &address);

/// Parses "https://host", a server that loads the playlist by itself and returns
/// it (the TTV.LOL API, for example luminous-ttv).
std::optional<QUrl> parsePlaylistServer(const QString &address);

/// @param query The parameters for Twitch, without an access token
QUrl makePlaylistServerUrl(const QUrl &server, const QString &login,
                           const QString &query);

/// A proxy that can be chosen in the settings
struct PlayerProxyPreset {
    QString name;
    QString address;
};
const std::vector<PlayerProxyPreset> &playerProxyPresets();

/// The value of the setting for using the user's own address
inline const QString PLAYER_PROXY_CUSTOM = QStringLiteral("custom");

enum class PlayerProxyStatus : std::uint8_t {
    /// Not using one
    None,
    Ok,
    /// It isn't used for a while, see #playerProxyFailed
    Failed,
    /// The user's own address is wrong
    Invalid,
};
PlayerProxyStatus playerProxyStatus();

/// The chosen server, if the proxy is one
std::optional<QUrl> playerPlaylistServer();

/// Whether new Twitch streams should be loaded through the proxy
bool shouldUsePlayerProxy();

/// Load streams without the proxy for a while, unless another one is
/// chosen.
void playerProxyFailed();

/// Loads a playlist of a stream. The callbacks are called in the GUI thread.
///
/// Twitch chooses the ads by where the playlists are loaded from, so only those
/// go through the proxy and the video doesn't.
///
/// @param caller The callbacks aren't called if this is destroyed
void requestPlaylist(const QUrl &url, QObject *caller, int timeoutMs,
                     bool viaProxy, NetworkSuccessCallback onSuccess,
                     NetworkErrorCallback onError);

}  // namespace chatterino
