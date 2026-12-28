// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QObject>
#include <QTimer>
#include <QUrl>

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

    /// @param playlistUrl The quality that had the ads
    void start(const QUrl &playlistUrl);
    void stop();

Q_SIGNALS:
    /// Loading the stream now starts without ads
    void adsOver();
    /// The playlist can't be loaded anymore
    void failed();

private:
    void loadPlaylist();
    void handleFailure(int status);

    QUrl playlistUrl_;
    QTimer timer_;
    int failures_ = 0;
    /// Used to ignore responses to old requests
    int request_ = 0;
};

}  // namespace chatterino
