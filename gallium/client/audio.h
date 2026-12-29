// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_CLIENT_AUDIO_H_
#define GALLIUM_CLIENT_AUDIO_H_

#include <memory>

#include "base/synchronization/lock.h"
#include "base/timer/timer.h"
#include "media/base/audio_fifo.h"
#include "media/base/audio_renderer_sink.h"
#include "services/audio/public/cpp/output_device.h"

namespace gallium {
struct AudioPacket;

class AudioPlayback final : public media::AudioRendererSink::RenderCallback {
 public:
  AudioPlayback();
  ~AudioPlayback() override;
  void Push(const AudioPacket& packet);
  void Stop();

 private:
  int Render(base::TimeDelta delay, base::TimeTicks timestamp,
             const media::AudioGlitchInfo& glitch, media::AudioBus* bus) override;
  void OnRenderError() override;

  base::Lock lock_;
  media::AudioFifo fifo_ GUARDED_BY(lock_){2, 7200};
  base::TimeTicks last_input_ GUARDED_BY(lock_);
  bool primed_ GUARDED_BY(lock_) = false;
  uint64_t rendered_ GUARDED_BY(lock_) = 0;
  uint64_t underrun_ GUARDED_BY(lock_) = 0;
  size_t peak_frames_ GUARDED_BY(lock_) = 0;
  size_t drops_ = 0;
  int layer_ = 0;
  int player_ = -1;
  base::TimeDelta offset_ = base::TimeDelta::Max();
  base::OneShotTimer idle_;
  std::unique_ptr<audio::OutputDevice> device_;
};
}  // namespace gallium

#endif  // GALLIUM_CLIENT_AUDIO_H_
