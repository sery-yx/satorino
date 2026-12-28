// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#pragma once

#include "player/HlsPlaylist.hpp"

#include <QObject>
#include <QTimer>

namespace chatterino {

/// Waits until the ads in a live stream are over, without loading the video.
///
/// Twitch counts down the ads of every viewer separately and only while their
/// playlist is being loaded.
class AdWatcher final : public QObject
{
    Q_OBJECT

public:
    explicit AdWatcher(QObject *parent = nullptr);

    /// @param variant The quality that had the ads
    void start(const HlsVariant &variant);
    void stop();

Q_SIGNALS:
    /// Loading the stream now starts without ads
    void adsOver();
    /// The playlist can't be loaded anymore
    void failed();

private:
    void loadPlaylist();
    void handleFailure(int status);

    HlsVariant variant_;
    QTimer timer_;
    int failures_ = 0;
    /// Used to ignore responses to old requests
    int request_ = 0;
};

}  // namespace chatterino
