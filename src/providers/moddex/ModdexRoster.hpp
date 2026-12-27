// SPDX-FileCopyrightText: 2026 Satorino contributors
//
// SPDX-License-Identifier: MIT

#pragma once

#include "messages/Emote.hpp"

#include <QByteArray>
#include <QString>

#include <optional>
#include <unordered_map>

namespace chatterino::moddex {

struct Roster {
    std::unordered_map<QString, EmotePtr> badges;  // by slug
    std::unordered_map<QString, QString> users;    // Twitch ID to slug
};

/// The reply of GET /v1/chat-badges
std::optional<Roster> parseRoster(const QByteArray &body);

struct Frame {
    enum class Kind {
        Other,
        Hello,
        Subscribed,
        Heartbeat,
        Changed,
    };

    Kind kind = Kind::Other;
    // Only for Changed. An empty slug means the badge was taken off.
    QString userID;
    QString slug;
};

/// A text frame from wss://ws.moddex.tv
Frame parseFrame(const QByteArray &data);

}  // namespace chatterino::moddex
