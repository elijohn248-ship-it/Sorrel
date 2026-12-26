// Copyright 2026 The Aureo Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_FILTERS_SYSTEM_VIDEO_DECODER_H_
#define MEDIA_FILTERS_SYSTEM_VIDEO_DECODER_H_

#include <memory>

#include "base/sequence_checker.h"
#include "media/base/hdr_metadata_reordering_map.h"
#include "media/base/media_export.h"
#include "media/base/video_decoder.h"
#include "media/base/video_decoder_config.h"
#include "media/system_codecs/system_codecs.h"

namespace media {

class MediaLog;

// H.264 through the FFmpeg installed on the computer (media/system_codecs).
// Follows FFmpegVideoDecoder, which has no H.264 decoder in this build.
class MEDIA_EXPORT SystemVideoDecoder : public VideoDecoder {
 public:
  explicit SystemVideoDecoder(std::unique_ptr<MediaLog> media_log);
  SystemVideoDecoder(const SystemVideoDecoder&) = delete;
  SystemVideoDecoder& operator=(const SystemVideoDecoder&) = delete;
  ~SystemVideoDecoder() override;

  // VideoDecoder implementation.
  VideoDecoderType GetDecoderType() const override;
  void Initialize(const VideoDecoderConfig& config,
                  bool low_delay,
                  CdmContext* cdm_context,
                  InitCB init_cb,
                  const OutputCB& output_cb,
                  const WaitingCB& waiting_cb) override;
  void Decode(scoped_refptr<DecoderBuffer> buffer, DecodeCB decode_cb) override;
  void Reset(base::OnceClosure closure) override;

 private:
  enum class State { kUninitialized, kNormal, kDecodeFinished, kError };

  DecoderStatus::Codes DecodeBuffer(const DecoderBuffer& buffer);
  bool Output(std::unique_ptr<system_codecs::Frame> frame);

  SEQUENCE_CHECKER(sequence_checker_);
  const std::unique_ptr<MediaLog> media_log_;
  State state_ = State::kUninitialized;
  DecoderStatus::Codes error_status_ = DecoderStatus::Codes::kFailed;
  OutputCB output_cb_;
  VideoDecoderConfig config_;
  HdrMetadataReorderingMap hdr_metadata_reordering_map_;
  std::unique_ptr<system_codecs::Decoder> decoder_;
};

}  // namespace media

#endif  // MEDIA_FILTERS_SYSTEM_VIDEO_DECODER_H_
