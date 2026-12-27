// SPDX-FileCopyrightText: 2026 Satorino contributors
//
// SPDX-License-Identifier: MIT

#pragma once

#include "common/websockets/WebSocketPool.hpp"
#include "providers/moddex/ModdexRoster.hpp"
#include "util/SatorinoReload.hpp"

#include <pajlada/signals/signalholder.hpp>
#include <QByteArray>
#include <QObject>
#include <QString>
#include <QTimer>

#include <memory>
#include <shared_mutex>
#include <unordered_map>
#include <vector>

namespace chatterino {

class BadgeElement;
class NetworkResult;

/// Chat badges from moddex.tv. The list of everyone who wears one is loaded
/// over HTTPS, the websocket then only sends the changes.
///
/// See https://api.moddex.tv/docs#ws-chat-badges
class ModdexBadges final : public QObject
{
public:
    void initialize();
    void refresh();

    /// Changes whenever somebody's badge might have. Only for the GUI thread.
    unsigned revision() const;
    /// The badge this user wears or null. Only for the GUI thread.
    std::shared_ptr<BadgeElement> badgeFor(const QString &userID) const;
    /// The name used by filters or empty. Can be used on any thread.
    QString filterName(const QString &userID) const;

private:
    void setEnabled(bool enabled);
    void requestRoster();
    void handleResponse(const NetworkResult &result);
    void applyRoster(moddex::Roster roster);
    void rosterFailed(const QByteArray &retryAfter);

    void connectSocket();
    void retrySocket();
    void handleFrame(const moddex::Frame &frame);
    void badgesChanged();

    // Message builders can run outside of the GUI thread. Only the GUI thread
    // writes, so it can read without locking.
    mutable std::shared_mutex mutex_;
    std::unordered_map<QString, QString> users_;
    std::unordered_map<QString, std::shared_ptr<BadgeElement>> badges_;
    unsigned revision_ = 0;

    bool enabled_ = false;
    bool requestInFlight_ = false;
    bool requestAgain_ = false;
    bool discardResponse_ = false;
    int rosterRetryMs_ = 30000;
    QByteArray etag_;
    /// Changes that the roster we're waiting for might not have yet
    std::unordered_map<QString, QString> changesInFlight_;
    std::vector<satorino::ReloadTicket> reloadTickets_;
    QTimer rosterRetry_;
    QTimer layoutTimer_;

    WebSocketPool pool_{QStringLiteral("Moddex")};
    WebSocketHandle socket_;
    QTimer reconnect_;
    int reconnectMs_ = 2000;
    // Expires callbacks that an old connection queued on the GUI thread
    struct Session {
    };
    std::shared_ptr<Session> session_;

    pajlada::Signals::SignalHolder connections_;
};

}  // namespace chatterino
