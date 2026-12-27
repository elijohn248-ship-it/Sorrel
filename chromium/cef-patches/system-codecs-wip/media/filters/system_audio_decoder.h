// Copyright 2026 The Aureo Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_FILTERS_SYSTEM_AUDIO_DECODER_H_
#define MEDIA_FILTERS_SYSTEM_AUDIO_DECODER_H_

#include <memory>

#include "base/memory/raw_ptr.h"
#include "base/sequence_checker.h"
#include "media/base/audio_buffer.h"
#include "media/base/audio_decoder.h"
#include "media/base/audio_decoder_config.h"
#include "media/base/media_export.h"
#include "media/system_codecs/system_codecs.h"

namespace media {

class AudioDiscardHelper;
class MediaLog;

// AAC through the FFmpeg installed on the computer (media/system_codecs).
// Follows FFmpegAudioDecoder, which has no AAC decoder in this build.
class MEDIA_EXPORT SystemAudioDecoder : public AudioDecoder {
 public:
  enum class ExecutionMode { kAsynchronous, kSynchronous };

  explicit SystemAudioDecoder(
      MediaLog* media_log,
      ExecutionMode mode = ExecutionMode::kAsynchronous);
  SystemAudioDecoder(const SystemAudioDecoder&) = delete;
  SystemAudioDecoder& operator=(const SystemAudioDecoder&) = delete;
  ~SystemAudioDecoder() override;

  // AudioDecoder implementation.
  AudioDecoderType GetDecoderType() const override;
  void Initialize(const AudioDecoderConfig& config,
                  CdmContext* cdm_context,
                  InitCB init_cb,
                  const OutputCB& output_cb,
                  const WaitingCB& waiting_cb) override;
  void Decode(scoped_refptr<DecoderBuffer> buffer, DecodeCB decode_cb) override;
  void Reset(base::OnceClosure closure) override;

 private:
  enum class State { kUninitialized, kNormal, kDecodeFinished, kError };

  bool DecodeBuffer(const DecoderBuffer& buffer);
  bool Output(const DecoderBuffer& buffer, const system_codecs::Frame& frame);
  void ResetTimestampState();

  template <typename Callback>
  Callback BindIfNeeded(Callback callback) const;

  SEQUENCE_CHECKER(sequence_checker_);
  const raw_ptr<MediaLog> media_log_;
  const ExecutionMode mode_;
  State state_ = State::kUninitialized;
  OutputCB output_cb_;
  AudioDecoderConfig config_;
  std::unique_ptr<AudioDiscardHelper> discard_helper_;
  scoped_refptr<AudioBufferMemoryPool> pool_;
  std::unique_ptr<system_codecs::Decoder> decoder_;
};

}  // namespace media

#endif  // MEDIA_FILTERS_SYSTEM_AUDIO_DECODER_H_
