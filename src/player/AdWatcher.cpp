// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#include "player/AdWatcher.hpp"

#include "common/network/NetworkResult.hpp"
#include "player/PlaylistRequest.hpp"

#include <chrono>

namespace {

using namespace std::chrono_literals;

constexpr auto INTERVAL = 2s;
constexpr int TIMEOUT_MS = 5'000;
constexpr int MAX_FAILURES = 5;

}  // namespace

namespace chatterino {

AdWatcher::AdWatcher(QObject *parent)
    : QObject(parent)
{
    this->timer_.setSingleShot(true);
    this->timer_.setInterval(INTERVAL);
    QObject::connect(&this->timer_, &QTimer::timeout, this,
                     &AdWatcher::loadPlaylist);
}

void AdWatcher::start(const HlsVariant &variant)
{
    this->stop();
    this->variant_ = variant;
    this->failures_ = 0;
    this->loadPlaylist();
}

void AdWatcher::stop()
{
    this->request_++;
    this->timer_.stop();
}

void AdWatcher::loadPlaylist()
{
    const auto request = ++this->request_;
    requestPlaylist(
        this->variant_.url, this, TIMEOUT_MS, this->variant_.viaProxy,
        [this, request](const NetworkResult &result) {
            if (request != this->request_)
            {
                return;
            }
            const auto playlist = parseHlsMediaPlaylist(
                QString::fromUtf8(result.getData()), this->variant_.url);
            if (!playlist)
            {
                this->handleFailure(0);
                return;
            }
            this->failures_ = 0;
            if (startsWithoutAds(*playlist))
            {
                Q_EMIT this->adsOver();
                return;
            }
            this->timer_.start();
        },
        [this, request](const NetworkResult &result) {
            if (request == this->request_)
            {
                this->handleFailure(result.status().value_or(0));
            }
        });
}

void AdWatcher::handleFailure(int status)
{
    this->failures_++;
    // 4xx means that the stream is over or that our access expired
    if ((status >= 400 && status < 500) || this->failures_ >= MAX_FAILURES)
    {
        if (this->variant_.viaProxy)
        {
            playerProxyFailed();
        }
        Q_EMIT this->failed();
        return;
    }
    this->timer_.start();
}

}  // namespace chatterino
