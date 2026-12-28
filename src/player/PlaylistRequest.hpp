// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#pragma once

#include "common/network/NetworkCommon.hpp"

#include <QNetworkProxy>
#include <QString>
#include <QUrl>

#include <optional>

class QObject;

namespace chatterino {

/// Parses "host:port", "http://user:password@host:port" or
/// "socks5://host:port".
std::optional<QNetworkProxy> parsePlayerProxy(const QString &address);

/// Whether new Twitch streams should be loaded through the user's proxy
bool shouldUsePlayerProxy();

/// Load streams without the proxy for a while, unless its address is changed.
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
