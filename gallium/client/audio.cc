// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/client/audio.h"

#include <algorithm>
#include <utility>

#include "base/logging.h"
#include "content/public/browser/audio_service.h"
#include "gallium/client/browser.h"
#include "media/base/audio_bus.h"
#include "media/base/audio_sample_types.h"
#include "services/audio/public/mojom/audio_service.mojom.h"

namespace gallium {
namespace {
constexpr auto kMaxAge = base::Milliseconds(150);
}

AudioPlayback::AudioPlayback() = default;
AudioPlayback::~AudioPlayback() = default;

void AudioPlayback::Push(const AudioPacket& packet) {
  if (layer_ != packet.layer || player_ != packet.player ||
      packet.pcm.empty()) {
    Stop();
  }
  if (packet.pcm.empty()) {
    return;
  }
  // Compare elapsed times, not absolute clocks on different hosts.
  const auto now = base::TimeTicks::Now();
  const auto offset = now.since_origin() - base::Microseconds(packet.ticks);
  offset_ = std::min(offset_, offset);
  if (offset - offset_ > kMaxAge) {
    ++drops_;
    return;
  }
  if (!device_) {
    layer_ = packet.layer;
    player_ = packet.player;
    mojo::PendingRemote<media::mojom::AudioStreamFactory> factory;
    content::GetAudioService().BindStreamFactory(factory.InitWithNewPipeAndPassReceiver());
    media::AudioParameters params(media::AudioParameters::AUDIO_PCM_LOW_LATENCY,
                                  media::ChannelLayoutConfig::Stereo(), 48000, 480);
    device_ = std::make_unique<audio::OutputDevice>(std::move(factory), params, this, "");
    device_->Play();
  }
  auto bus = media::AudioBus::Create(2, packet.pcm.size() / 4);
  bus->FromInterleavedBytes<media::SignedInt16SampleTypeTraits>(base::as_byte_span(packet.pcm));
  idle_.Start(FROM_HERE, kMaxAge, this, &AudioPlayback::Stop);
  base::AutoLock lock(lock_);
  if (now - last_input_ > kMaxAge || fifo_.frames() + bus->frames() > fifo_.max_frames()) {
    drops_ += fifo_.frames() != 0;
    fifo_.Clear();
    primed_ = false;
  }
  last_input_ = now;
  fifo_.Push(bus.get());
  peak_frames_ = std::max(peak_frames_, fifo_.frames());
  primed_ |= fifo_.frames() >= 2400;
}

void AudioPlayback::Stop() {
  idle_.Stop();
  device_.reset();
  offset_ = base::TimeDelta::Max();
  base::AutoLock lock(lock_);
  if (layer_ || player_ >= 0) {
    LOG(INFO) << "gallium audio frames=" << rendered_ << " underrun=" << underrun_
              << " peak_ms=" << peak_frames_ / 48 << " drops=" << drops_;
  }
  layer_ = 0;
  player_ = -1;
  drops_ = peak_frames_ = rendered_ = underrun_ = 0;
  primed_ = false;
  fifo_.Clear();
}

int AudioPlayback::Render(base::TimeDelta, base::TimeTicks,
                          const media::AudioGlitchInfo&, media::AudioBus* bus) {
  bus->Zero();
  base::AutoTryLock lock(lock_);
  if (!lock.is_acquired() || !primed_ || base::TimeTicks::Now() - last_input_ > kMaxAge) {
    return bus->frames();
  }
  lock_.AssertAcquired();
  const int frames = std::min<int>(fifo_.frames(), bus->frames());
  rendered_ += frames;
  underrun_ += bus->frames() - frames;
  if (frames) {
    fifo_.Consume(bus, 0, frames);
  }
  return bus->frames();
}

void AudioPlayback::OnRenderError() {
  LOG(ERROR) << "gallium audio output unavailable";
}
}  // namespace gallium
