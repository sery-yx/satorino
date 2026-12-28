// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "player/StreamPipeline.hpp"

#include "common/QLogging.hpp"
#include "player/FrameSink.hpp"
#include "player/PlaybackSession.hpp"

#include <algorithm>

namespace {

using namespace std::chrono_literals;

constexpr auto CHECK_INTERVAL = 200ms;

/// Pause when there's less than this. Running out completely would make the
/// decoder skip.
constexpr double MIN_BUFFERED_SECONDS = 0.25;
/// Continue once there's this much again
constexpr double RESUME_BUFFERED_SECONDS = 2.0;
/// Normally, there are about 4 seconds. This gets more with every hiccup.
constexpr double MAX_BUFFERED_SECONDS = 14.0;
/// satorino: For low latency. There are normally up to two segments, which are
/// 2 seconds long on most streams.
constexpr double MAX_BUFFERED_SECONDS_LOW_LATENCY = 5.5;
constexpr double MAX_BUFFERED_SEGMENTS_LOW_LATENCY = 2.75;
/// Going back to live shouldn't happen all the time if it doesn't help
constexpr auto LOW_LATENCY_CATCH_UP_AFTER = 20s;

/// If nothing was played for this long (even though it could), it's stuck
constexpr auto STUCK_TIMEOUT = 8s;

}  // namespace

namespace chatterino {

StreamPipeline::StreamPipeline(HlsVariant variant,
                               std::shared_ptr<FrameSink> frames,
                               Options options, QObject *parent)
    : QObject(parent)
    , variant_(std::move(variant))
    , options_(options)
    , frames_(std::move(frames))
    , source_(this->variant_.url, this->variant_.viaProxy,
              this->options_.lowLatency)
{
    QObject::connect(&this->source_, &HlsSource::segmentLoaded, this,
                     &StreamPipeline::handleSegment);
    QObject::connect(&this->source_, &HlsSource::durationCorrected, this,
                     &StreamPipeline::correctDuration);
    QObject::connect(&this->source_, &HlsSource::ended, this, [this] {
        this->sourceEnded_ = true;
        if (this->parts_.empty())
        {
            Q_EMIT this->ended();
            return;
        }
        this->parts_.back().session->finish();
    });
    // what's loaded is still played, see playNextPart()
    QObject::connect(&this->source_, &HlsSource::failed, this,
                     &StreamPipeline::fail);

    this->checkTimer_.setInterval(CHECK_INTERVAL);
    QObject::connect(&this->checkTimer_, &QTimer::timeout, this,
                     &StreamPipeline::check);
}

StreamPipeline::~StreamPipeline() = default;

void StreamPipeline::start()
{
    this->source_.start();
}

void StreamPipeline::activate()
{
    this->active_ = true;
    this->sinceProgress_.start();
    this->sinceActivated_.start();
    this->checkTimer_.start();
    if (!this->parts_.empty() && this->parts_.front().ready)
    {
        this->parts_.front().session->play();
    }
}

void StreamPipeline::setVolume(int volume, bool muted)
{
    this->volume_ = volume;
    this->muted_ = muted;
    for (const auto &part : this->parts_)
    {
        this->applyVolume(part);
    }
}

void StreamPipeline::applyVolume(const Part &part) const
{
    part.session->setVolume(
        this->volume_, this->muted_ || (part.isAd && this->options_.hideAds));
}

const HlsVariant &StreamPipeline::variant() const
{
    return this->variant_;
}

bool StreamPipeline::isStalled() const
{
    return this->stalled_;
}

bool StreamPipeline::isTooSlow() const
{
    return this->stalled_ && !this->parts_.empty() &&
           this->parts_.front().ready && !this->parts_.front().isAd;
}

bool StreamPipeline::isAd() const
{
    return !this->parts_.empty() && this->parts_.front().isAd;
}

bool StreamPipeline::isHiddenAd() const
{
    return this->options_.hideAds && this->isAd();
}

double StreamPipeline::buffered() const
{
    double total = 0;
    for (const auto &part : this->parts_)
    {
        total += part.session->buffered();
    }
    return total;
}

void StreamPipeline::handleSegment(const HlsSegment &segment,
                                   const QByteArray &header,
                                   const QByteArray &data)
{
    if (this->failed_)
    {
        return;
    }

    if (this->parts_.empty() || segment.discontinuity ||
        header != this->header_)
    {
        if (!this->parts_.empty())
        {
            this->parts_.back().session->finish();
        }
        if (!this->addPart(segment))
        {
            return;
        }
        this->header_ = header;
        this->parts_.back().session->append(header, 0);
    }
    this->parts_.back().session->append(data, segment.duration);
    this->segmentDuration_ = segment.duration;
}

void StreamPipeline::correctDuration(int64_t sequence, double difference)
{
    for (auto it = this->parts_.rbegin(); it != this->parts_.rend(); ++it)
    {
        if (it->sequence <= sequence)
        {
            it->session->correctDuration(difference);
            return;
        }
    }
}

bool StreamPipeline::addPart(const HlsSegment &segment)
{
    auto session = PlaybackSession::create(this->frames_);
    if (session == nullptr)
    {
        this->fail("Can't create a player");
        return false;
    }

    auto *added = session.get();
    // Everything is queued, because the session can't be destroyed while it's
    // emitting a signal.
    QObject::connect(
        added, &PlaybackSession::ready, this,
        [this, added] {
            for (auto &part : this->parts_)
            {
                if (part.session.get() == added)
                {
                    part.ready = true;
                }
            }
            if (this->parts_.front().session.get() != added)
            {
                // decodes the first frame, so there's no delay later
                added->pause();
                return;
            }
            if (this->active_)
            {
                this->playFirstPart();
            }
            if (!this->ready_)
            {
                this->ready_ = true;
                Q_EMIT this->ready();
            }
        },
        Qt::QueuedConnection);
    QObject::connect(
        added, &PlaybackSession::ended, this,
        [this, added] {
            if (!this->parts_.empty() &&
                this->parts_.front().session.get() == added)
            {
                this->playNextPart();
            }
        },
        Qt::QueuedConnection);
    QObject::connect(added, &PlaybackSession::failed, this,
                     &StreamPipeline::fail, Qt::QueuedConnection);

    this->parts_.emplace_back(Part{
        .session = std::move(session),
        .sequence = segment.sequence,
        .isAd = segment.isAd,
    });
    this->applyVolume(this->parts_.back());
    if (this->parts_.size() == 1)
    {
        Q_EMIT this->changed();
    }
    return true;
}

void StreamPipeline::playNextPart()
{
    this->parts_.pop_front();
    this->sinceProgress_.restart();

    if (this->parts_.empty())
    {
        if (this->sourceEnded_)
        {
            Q_EMIT this->ended();
        }
        else
        {
            this->setStalled(true);
        }
        return;
    }

    if (this->parts_.front().ready)
    {
        this->playFirstPart();
    }
    Q_EMIT this->changed();
}

void StreamPipeline::playFirstPart()
{
    this->parts_.front().session->play();
    this->setStalled(false);
}

void StreamPipeline::check()
{
    if (this->parts_.empty() || !this->parts_.front().ready)
    {
        this->setStalled(true);
        if (std::chrono::milliseconds(this->sinceProgress_.elapsed()) >
            2 * STUCK_TIMEOUT)
        {
            this->fail("The stream stopped loading");
        }
        return;
    }

    auto &session = *this->parts_.front().session;
    const auto buffered = session.buffered();
    const bool canPlay = session.isFinished() ||
                         buffered >= (this->stalled_ ? RESUME_BUFFERED_SECONDS
                                                     : MIN_BUFFERED_SECONDS);

    if (canPlay && this->stalled_)
    {
        session.play();
        this->setStalled(false);
    }
    else if (!canPlay && !this->stalled_)
    {
        qCDebug(chatterinoPlayer) << "Stalled";
        this->ranOut_ = true;
        session.pause();
        this->setStalled(true);
    }

    if (buffered != this->lastBuffered_)
    {
        this->lastBuffered_ = buffered;
        this->sinceProgress_.restart();
    }
    else if (std::chrono::milliseconds(this->sinceProgress_.elapsed()) >
             STUCK_TIMEOUT)
    {
        this->fail("The stream got stuck");
        return;
    }

    if (this->buffered() > this->maxBuffered())
    {
        Q_EMIT this->tooFarBehind();
    }
}

double StreamPipeline::maxBuffered() const
{
    // The delay only grows if it ran out. More is loaded for ads, see
    // HlsSource.
    if (!this->options_.lowLatency || !this->ranOut_ || this->isAd() ||
        std::chrono::milliseconds(this->sinceActivated_.elapsed()) <
            LOW_LATENCY_CATCH_UP_AFTER)
    {
        return MAX_BUFFERED_SECONDS;
    }
    return std::clamp(
        this->segmentDuration_ * MAX_BUFFERED_SEGMENTS_LOW_LATENCY,
        MAX_BUFFERED_SECONDS_LOW_LATENCY, MAX_BUFFERED_SECONDS);
}

void StreamPipeline::setStalled(bool stalled)
{
    if (this->stalled_ == stalled)
    {
        return;
    }
    this->stalled_ = stalled;
    Q_EMIT this->changed();
}

void StreamPipeline::fail(const QString &reason)
{
    if (this->failed_)
    {
        return;
    }
    this->failed_ = true;
    this->checkTimer_.stop();
    Q_EMIT this->failed(reason);
}

}  // namespace chatterino
