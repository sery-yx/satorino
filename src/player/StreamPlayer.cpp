// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "player/StreamPlayer.hpp"

#include "common/QLogging.hpp"
#include "player/PlayerChannel.hpp"
#include "player/StreamPipeline.hpp"
#include "singletons/Settings.hpp"

#include <algorithm>

namespace {

using namespace Qt::Literals;
using namespace std::chrono_literals;

/// How often to check if an offline channel is live
constexpr auto OFFLINE_INTERVAL = 30s;

/// After this many, an error is shown and it's only tried once in a while
constexpr int MAX_FAILURES = 4;
constexpr auto FAILED_INTERVAL = 30s;
/// If a stream played for this long, old failures don't matter anymore
constexpr auto STABLE_AFTER = 30s;

/// Changing the size of a split shouldn't constantly change the quality
constexpr auto RESIZE_DELAY = 1500ms;
/// Switching between tabs shouldn't do it either
constexpr auto HIDDEN_DELAY = 10s;

/// Automatic lowers the quality if there are two stalls within this time...
constexpr auto STALL_WINDOW = 60s;
/// ... and tries a better one again after this
constexpr auto LOWER_QUALITY_FOR = 5min;

/// satorino: Try to find a recording again after this
constexpr auto RECORDING_RETRY = 60s;
constexpr auto REFRESH_LIVE_INTERVAL = 10s;
constexpr auto SETTINGS_DELAY = 1500ms;

}  // namespace

namespace chatterino {

StreamPlayer::StreamPlayer(std::shared_ptr<const PlayerChannel> channel,
                           PlayerOptions options, QObject *parent)
    : QObject(parent)
    , channel_(std::move(channel))
    , options_(std::move(options))
    , frames_(std::make_shared<FrameSink>())
{
    this->retryTimer_.setSingleShot(true);
    QObject::connect(&this->retryTimer_, &QTimer::timeout, this,
                     &StreamPlayer::find);

    this->stableTimer_.setSingleShot(true);
    this->stableTimer_.setInterval(STABLE_AFTER);
    QObject::connect(&this->stableTimer_, &QTimer::timeout, this, [this] {
        this->failures_ = 0;
    });

    this->qualityTimer_.setSingleShot(true);
    QObject::connect(&this->qualityTimer_, &QTimer::timeout, this,
                     &StreamPlayer::updateQuality);

    this->maxBandwidthTimer_.setSingleShot(true);
    this->maxBandwidthTimer_.setInterval(LOWER_QUALITY_FOR);
    QObject::connect(&this->maxBandwidthTimer_, &QTimer::timeout, this, [this] {
        this->maxBandwidth_.reset();
        this->updateQuality();
    });

    QObject::connect(&this->adWatcher_, &AdWatcher::adsOver, this,
                     &StreamPlayer::goBackToLive);
    QObject::connect(&this->adWatcher_, &AdWatcher::failed, this,
                     &StreamPlayer::refreshLive);
    this->refreshTimer_.setSingleShot(true);
    this->refreshTimer_.setInterval(REFRESH_LIVE_INTERVAL);
    QObject::connect(&this->refreshTimer_, &QTimer::timeout, this,
                     &StreamPlayer::refreshLive);

    if (this->channel_->platform() == PlayerChannel::Platform::Twitch)
    {
        this->settingsTimer_.setSingleShot(true);
        this->settingsTimer_.setInterval(SETTINGS_DELAY);
        QObject::connect(&this->settingsTimer_, &QTimer::timeout, this,
                         &StreamPlayer::reloadForAds);
        getSettings()->satorinoPlayerBlockAds.connect(
            [this] {
                this->settingsTimer_.start();
            },
            this->settingsConnections_, false);
        getSettings()->satorinoPlayerProxy.connect(
            [this] {
                this->settingsTimer_.start();
            },
            this->settingsConnections_, false);
        getSettings()->satorinoPlayerAdRecording.connect(
            [this] {
                if (this->isHiddenAd())
                {
                    this->sinceRecordingFailed_.invalidate();
                    this->blockAds(*this->active_);
                    Q_EMIT this->changed();
                }
            },
            this->settingsConnections_, false);
    }
}

StreamPlayer::~StreamPlayer() = default;

void StreamPlayer::play()
{
    if (this->active_ || this->state_ == State::Loading)
    {
        return;
    }

    this->failures_ = 0;
    if (this->variants_.empty())
    {
        this->find();
        return;
    }

    // Asking for the stream again would start with ads again, so what we have
    // is used for as long as it works.
    this->setState(State::Loading);
    this->updateQuality();
}

void StreamPlayer::pause()
{
    if (this->state_ == State::Stopped || this->state_ == State::Paused)
    {
        return;
    }

    // This is live, so there's no reason to load what won't be watched. The
    // last frame stays visible.
    this->stop();
    this->setState(State::Paused);
}

void StreamPlayer::togglePaused()
{
    switch (this->state_)
    {
        case State::Loading:
        case State::Playing:
        case State::Buffering:
            this->pause();
            break;
        case State::Offline:
        case State::Failed:
            this->reload();
            break;
        case State::Stopped:
        case State::Paused:
            this->play();
            break;
    }
}

void StreamPlayer::reload()
{
    this->stop();
    this->variants_.clear();
    this->failures_ = 0;
    this->setState(State::Loading);
    this->find();
}

StreamPlayer::State StreamPlayer::state() const
{
    return this->state_;
}

bool StreamPlayer::isRunning() const
{
    return this->state_ == State::Playing || this->state_ == State::Loading ||
           this->state_ == State::Buffering;
}

const QString &StreamPlayer::errorMessage() const
{
    return this->errorMessage_;
}

bool StreamPlayer::isAd() const
{
    return this->active_ && this->active_->isAd();
}

bool StreamPlayer::isHiddenAd() const
{
    return this->active_ && this->active_->isHiddenAd();
}

QString StreamPlayer::hiddenAdReason() const
{
    if (!getSettings()->satorinoPlayerAdRecording)
    {
        return u"Playing the recording during ads is turned off"_s;
    }
    if (this->findingRecording_ ||
        (this->pending_ && this->pending_->isRecording()))
    {
        return u"Switching to the recording..."_s;
    }
    if (this->sinceRecordingFailed_.isValid())
    {
        return u"There's no recording that can be played"_s;
    }
    return u"The stream continues after the ads"_s;
}

bool StreamPlayer::isBlockingAd() const
{
    return this->active_ && this->active_->isRecording();
}

const PlayerOptions &StreamPlayer::options() const
{
    return this->options_;
}

bool StreamPlayer::isSilent() const
{
    return this->options_.muted || this->options_.volume == 0;
}

void StreamPlayer::setVolume(int volume)
{
    volume = std::clamp(volume, 0, 100);
    if (this->options_.volume == volume)
    {
        return;
    }
    this->options_.volume = volume;
    this->applyVolume();
    Q_EMIT this->optionsChanged();
}

void StreamPlayer::setMuted(bool muted)
{
    if (this->options_.muted == muted)
    {
        return;
    }
    this->options_.muted = muted;
    this->applyVolume();
    Q_EMIT this->optionsChanged();
}

void StreamPlayer::setQuality(const QString &quality)
{
    if (this->options_.quality == quality)
    {
        return;
    }
    this->options_.quality = quality;
    this->maxBandwidth_.reset();
    this->maxBandwidthTimer_.stop();
    if (this->active_ || this->pending_)
    {
        this->updateQuality();
    }
    Q_EMIT this->optionsChanged();
}

const std::vector<HlsVariant> &StreamPlayer::variants() const
{
    return this->variants_;
}

const HlsVariant *StreamPlayer::currentVariant() const
{
    return this->active_ ? &this->active_->variant() : nullptr;
}

const FrameSink &StreamPlayer::frames() const
{
    return *this->frames_;
}

void StreamPlayer::setVisibleSize(QSize size)
{
    if (this->visibleSize_ == size)
    {
        return;
    }
    const bool wasHidden = this->visibleSize_.isEmpty();
    this->visibleSize_ = size;
    this->frames_->setTargetSize(size);

    if (size.isEmpty())
    {
        this->qualityTimer_.start(HIDDEN_DELAY);
    }
    else if (wasHidden)
    {
        this->qualityTimer_.stop();
        if (this->active_ || this->pending_)
        {
            this->updateQuality();
        }
    }
    else
    {
        this->qualityTimer_.start(RESIZE_DELAY);
    }
}

void StreamPlayer::find()
{
    if (!HAVE_STREAM_PLAYER)
    {
        this->errorMessage_ = u"This build of satorino can't play streams"_s;
        this->setState(State::Failed);
        return;
    }

    this->request_++;
    // keep showing why it isn't playing when this is just another try
    if (this->state_ != State::Offline && this->state_ != State::Failed)
    {
        this->setState(State::Loading);
    }

    findStream(*this->channel_, this,
               [this, request = this->request_](StreamResult result) {
                   if (request == this->request_)
                   {
                       this->handleStream(std::move(result));
                   }
               });
}

void StreamPlayer::handleStream(StreamResult result)
{
    if (result)
    {
        this->variants_ = *std::move(result);
        this->setState(State::Loading);
        this->updateQuality();
        return;
    }

    auto error = std::move(result).error();
    qCDebug(chatterinoPlayer)
        << "No stream for" << this->channel_->getName() << error.message;
    switch (error.kind)
    {
        case StreamError::Kind::Offline:
            this->frames_->clear();
            this->errorMessage_.clear();
            this->setState(State::Offline);
            this->retryTimer_.start(OFFLINE_INTERVAL);
            break;
        case StreamError::Kind::Unavailable:
            this->frames_->clear();
            this->errorMessage_ = std::move(error.message);
            this->setState(State::Failed);
            break;
        case StreamError::Kind::Other:
            this->restart(error.message);
            break;
    }
}

void StreamPlayer::updateQuality()
{
    this->qualityTimer_.stop();

    // don't start something that was paused or isn't running
    if (!this->active_ && !this->pending_ && this->state_ != State::Loading)
    {
        return;
    }

    // satorino: the recording has its own list of qualities
    if (this->isBlockingAd() && this->pending_ &&
        !this->pending_->isRecording())
    {
        // almost back to live
        this->qualityTimer_.start(RESIZE_DELAY);
        return;
    }
    const auto &current = this->pending_ ? this->pending_ : this->active_;
    const bool recording = current && current->isRecording();

    const auto *variant = pickHlsVariant(
        recording ? this->recordingVariants_ : this->variants_,
        this->options_.quality, this->visibleSize_.height(),
        this->maxBandwidth_);
    if (variant == nullptr)
    {
        return;
    }

    if (this->pending_ && this->pending_->variant() == *variant)
    {
        return;
    }
    if (this->active_ && this->active_->variant() == *variant)
    {
        this->pending_.reset();
        return;
    }

    this->startPipeline(*variant, recording);
}

void StreamPlayer::startPipeline(const HlsVariant &variant, bool recording)
{
    qCDebug(chatterinoPlayer)
        << "Loading" << this->channel_->getName() << variant.name
        << (recording ? "(recording)" : "");

    const bool blockAds =
        getSettings()->satorinoPlayerBlockAds &&
        this->channel_->platform() == PlayerChannel::Platform::Twitch;
    this->pending_ = std::make_unique<StreamPipeline>(
        variant, this->frames_,
        StreamPipeline::Options{
            .recording = recording,
            .muteAds = blockAds,
        });
    auto *pipeline = this->pending_.get();
    pipeline->setVolume(this->options_.volume, this->options_.muted);

    // Queued, because these destroy the pipeline that emitted the signal. It
    // could've been replaced until then.
    QObject::connect(
        pipeline, &StreamPipeline::ready, this,
        [this, pipeline] {
            if (this->pending_.get() == pipeline)
            {
                this->usePending();
            }
        },
        Qt::QueuedConnection);
    QObject::connect(
        pipeline, &StreamPipeline::failed, this,
        [this, pipeline](const QString &reason) {
            if ((this->pending_.get() == pipeline ||
                 this->active_.get() == pipeline) &&
                pipeline->isRecording())
            {
                qCDebug(chatterinoPlayer) << "Recording failed:" << reason;
                this->recordingFailed();
                return;
            }
            if (this->pending_.get() == pipeline && this->active_)
            {
                // what's playing still works, so this can be tried later
                this->pending_.reset();
                if (this->isBlockingAd())
                {
                    this->refreshTimer_.start();
                    return;
                }
                this->qualityTimer_.start(HIDDEN_DELAY);
                return;
            }
            if (this->pending_.get() == pipeline ||
                this->active_.get() == pipeline)
            {
                this->restart(reason);
            }
        },
        Qt::QueuedConnection);
    QObject::connect(
        pipeline, &StreamPipeline::ended, this,
        [this, pipeline] {
            if (this->active_.get() == pipeline ||
                (this->pending_.get() == pipeline && !this->active_))
            {
                // it's most likely offline, but this could be a new broadcast
                this->stop();
                this->variants_.clear();
                this->find();
            }
        },
        Qt::QueuedConnection);
    QObject::connect(pipeline, &StreamPipeline::changed, this,
                     [this, pipeline] {
                         if (this->active_.get() == pipeline)
                         {
                             this->updateState();
                         }
                     });
    QObject::connect(
        pipeline, &StreamPipeline::tooFarBehind, this,
        [this, pipeline] {
            if (this->active_.get() == pipeline && !this->pending_)
            {
                qCDebug(chatterinoPlayer) << "Too far behind, going to live";
                this->startPipeline(HlsVariant(pipeline->variant()),
                                    pipeline->isRecording());
            }
        },
        Qt::QueuedConnection);
    if (blockAds && !recording)
    {
        QObject::connect(
            pipeline, &StreamPipeline::adsFound, this,
            [this, pipeline] {
                if (this->pending_.get() == pipeline ||
                    this->active_.get() == pipeline)
                {
                    this->blockAds(*pipeline);
                }
            },
            Qt::QueuedConnection);
    }

    pipeline->start();
}

void StreamPlayer::usePending()
{
    this->active_ = std::move(this->pending_);
    this->active_->activate();
    if (this->active_->isRecording())
    {
        this->adWatcher_.start(this->adVariant_);
    }
    if (this->active_->variant().isAudioOnly())
    {
        this->frames_->clear();
    }
    this->stableTimer_.start();
    this->updateState();
    // this could be another quality in the same state
    Q_EMIT this->changed();
}

void StreamPlayer::blockAds(const StreamPipeline &pipeline)
{
    this->adVariant_ = pipeline.variant();

    if (this->isBlockingAd())
    {
        // going back to live was too early
        this->pending_.reset();
        this->adWatcher_.start(this->adVariant_);
        return;
    }
    // without it, the ad is only muted and covered
    if (!getSettings()->satorinoPlayerAdRecording || this->findingRecording_ ||
        (this->pending_ && this->pending_->isRecording()) ||
        (this->sinceRecordingFailed_.isValid() &&
         std::chrono::milliseconds(this->sinceRecordingFailed_.elapsed()) <
             RECORDING_RETRY))
    {
        return;
    }

    this->findingRecording_ = true;
    findRecording(
        *this->channel_, this,
        [this, request = this->request_](StreamResult result) {
            if (request != this->request_)
            {
                return;
            }
            this->findingRecording_ = false;

            const auto *variant =
                result ? pickHlsVariant(*result, this->options_.quality,
                                        this->visibleSize_.height(),
                                        this->maxBandwidth_)
                       : nullptr;
            if (variant == nullptr)
            {
                qCDebug(chatterinoPlayer)
                    << "No recording for" << this->channel_->getName();
                this->sinceRecordingFailed_.start();
                Q_EMIT this->changed();
                return;
            }
            this->sinceRecordingFailed_.invalidate();
            const auto picked = *variant;
            this->recordingVariants_ = *std::move(result);
            this->startPipeline(picked, true);
        });
}

void StreamPlayer::recordingFailed()
{
    const bool wasActive = this->isBlockingAd();
    this->sinceRecordingFailed_.start();
    if (this->pending_ && this->pending_->isRecording())
    {
        this->pending_.reset();
        if (this->active_)
        {
            // it can still go back to live
            Q_EMIT this->changed();
            return;
        }
    }
    if (wasActive)
    {
        this->active_.reset();
        this->adWatcher_.stop();
        this->refreshTimer_.stop();
        if (this->pending_)
        {
            this->setState(State::Loading);
            return;
        }
    }

    // the ad is muted and covered
    this->setState(State::Loading);
    if (this->variants_.empty())
    {
        this->find();
        return;
    }
    this->updateQuality();
}

void StreamPlayer::reloadForAds()
{
    if (!this->active_ && !this->pending_)
    {
        // it's used the next time the stream is loaded
        return;
    }
    if (this->state_ == State::Paused || this->state_ == State::Stopped)
    {
        return;
    }
    this->stop();
    this->variants_.clear();
    this->find();
}

void StreamPlayer::refreshLive()
{
    if (!this->isBlockingAd())
    {
        return;
    }
    this->refreshTimer_.stop();

    findStream(*this->channel_, this,
               [this, request = this->request_](StreamResult result) {
                   if (request != this->request_ || !this->isBlockingAd())
                   {
                       return;
                   }
                   if (!result)
                   {
                       // the recording ends as well if they're offline
                       this->refreshTimer_.start();
                       return;
                   }
                   this->variants_ = *std::move(result);
                   this->adVariant_ = this->variants_.front();
                   this->adWatcher_.start(this->adVariant_);
                   Q_EMIT this->changed();
               });
}

void StreamPlayer::goBackToLive()
{
    if (!this->isBlockingAd())
    {
        return;
    }
    const auto *variant =
        pickHlsVariant(this->variants_, this->options_.quality,
                       this->visibleSize_.height(), this->maxBandwidth_);
    if (variant == nullptr)
    {
        this->refreshLive();
        return;
    }
    this->startPipeline(HlsVariant(*variant));
}

void StreamPlayer::restart(const QString &reason)
{
    this->stop();
    // they might've expired
    this->variants_.clear();
    this->failures_++;
    qCDebug(chatterinoPlayer) << "Restarting" << this->channel_->getName()
                              << "attempt" << this->failures_ << reason;

    if (this->failures_ > MAX_FAILURES)
    {
        this->errorMessage_ = reason;
        this->setState(State::Failed);
        this->retryTimer_.start(FAILED_INTERVAL);
        return;
    }

    this->setState(State::Loading);
    this->retryTimer_.start(1s * (this->failures_ * this->failures_));
}

void StreamPlayer::stop()
{
    this->request_++;
    this->retryTimer_.stop();
    this->stableTimer_.stop();
    this->qualityTimer_.stop();
    this->refreshTimer_.stop();
    this->adWatcher_.stop();
    this->findingRecording_ = false;
    this->pending_.reset();
    this->active_.reset();
}

void StreamPlayer::updateState()
{
    if (!this->active_)
    {
        return;
    }

    const bool stalled = this->active_->isStalled();
    if (this->active_->isTooSlow() && this->state_ == State::Playing)
    {
        const bool frequent = this->lastStall_.isValid() &&
                              std::chrono::milliseconds(
                                  this->lastStall_.elapsed()) < STALL_WINDOW;
        this->lastStall_.start();
        if (frequent && this->options_.quality.isEmpty())
        {
            // only the ones that are smaller than the current one
            this->maxBandwidth_ = this->active_->variant().bandwidth - 1;
            this->maxBandwidthTimer_.start();
            this->qualityTimer_.start(0ms);
        }
    }

    const auto newState = stalled ? State::Buffering : State::Playing;
    if (this->state_ == newState)
    {
        // might be an ad now
        Q_EMIT this->changed();
        return;
    }
    this->setState(newState);
}

void StreamPlayer::setState(State state)
{
    if (this->state_ == state)
    {
        return;
    }
    this->state_ = state;
    Q_EMIT this->changed();
}

void StreamPlayer::applyVolume()
{
    for (const auto &pipeline : {this->active_.get(), this->pending_.get()})
    {
        if (pipeline != nullptr)
        {
            pipeline->setVolume(this->options_.volume, this->options_.muted);
        }
    }
}

}  // namespace chatterino
