// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_BASE_CLEAR_MEDIA_EXPORT_H_
#define MEDIA_BASE_CLEAR_MEDIA_EXPORT_H_

#include <optional>

#include "media/base/demuxer.h"
#include "media/base/pipeline_status.h"
#include "media/base/video_frame_metadata.h"

namespace media {
// Renderer-side vetoes only. None of these signals establishes provenance.
inline bool DirectExportSource(std::optional<DemuxerType> type,
                               bool unredirected,
                               bool tainted) {
  return type == DemuxerType::kFFmpegDemuxer && unredirected && !tainted;
}

template <typename Decoder>
bool ExportDecoderBlocked(const PipelineInfo<Decoder>& info) {
  // kNone is an uninitialized decoder, not evidence of clear playback.
  return info.is_platform_decoder || info.has_decrypting_demuxer_stream ||
         (info.encryption_type != EncryptionType::kNone &&
          info.encryption_type != EncryptionType::kClear);
}

inline bool ExportFrameBlocked(const VideoFrameMetadata& metadata) {
#if BUILDFLAG(USE_VAAPI)
  if (metadata.hw_va_protected_session_id) {
    return true;
  }
#endif
  return metadata.protected_video || metadata.hw_protected ||
         metadata.dcomp_surface || metadata.end_of_stream;
}
}  // namespace media

#endif  // MEDIA_BASE_CLEAR_MEDIA_EXPORT_H_
