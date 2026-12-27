// Copyright 2026 The Aureo Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/filters/system_audio_decoder.h"

#include <utility>
#include <vector>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "media/base/audio_discard_helper.h"
#include "media/base/channel_layout.h"
#include "media/base/decoder_buffer.h"
#include "media/base/limits.h"
#include "media/base/media_log.h"
#include "media/base/timestamp_constants.h"
#include "media/ffmpeg/ffmpeg_common.h"

namespace media {

namespace {

ChannelLayout ToChannelLayout(uint64_t mask, int channels) {
  if (mask) {
    // Only turns the mask into Chromium's name for it; nothing is decoded with
    // the bundled FFmpeg.
    AVChannelLayout layout = {};
    if (av_channel_layout_from_mask(&layout, mask) == 0 &&
        layout.nb_channels == channels) {
      const ChannelLayout result = ChannelLayoutToChromeChannelLayout(layout);
      if (result != CHANNEL_LAYOUT_UNSUPPORTED) {
        return result;
      }
    }
  }
  return GuessChannelLayout(channels);
}

}  // namespace

SystemAudioDecoder::SystemAudioDecoder(MediaLog* media_log, ExecutionMode mode)
    : media_log_(media_log),
      mode_(mode),
      pool_(base::MakeRefCounted<AudioBufferMemoryPool>()) {
  DETACH_FROM_SEQUENCE(sequence_checker_);
}

SystemAudioDecoder::~SystemAudioDecoder() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

template <typename Callback>
Callback SystemAudioDecoder::BindIfNeeded(Callback callback) const {
  return mode_ == ExecutionMode::kAsynchronous
             ? base::BindPostTaskToCurrentDefault(std::move(callback))
             : std::move(callback);
}

AudioDecoderType SystemAudioDecoder::GetDecoderType() const {
  return AudioDecoderType::kFFmpeg;
}

void SystemAudioDecoder::Initialize(const AudioDecoderConfig& config,
                                    CdmContext* /* cdm_context */,
                                    InitCB init_cb,
                                    const OutputCB& output_cb,
                                    const WaitingCB& /* waiting_cb */) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(config.IsValidConfig());

  InitCB bound_init_cb = BindIfNeeded(std::move(init_cb));
  if (config.is_encrypted()) {
    std::move(bound_init_cb)
        .Run(DecoderStatus::Codes::kUnsupportedEncryptionMode);
    return;
  }

  decoder_.reset();
  if (config.codec() == AudioCodec::kAAC &&
      config.profile() != AudioCodecProfile::kXHE_AAC) {
    system_codecs::Config system_config;
    system_config.codec = system_codecs::CodecId::kAac;
    system_config.extra_data = config.extra_data().data();
    system_config.extra_data_size = config.extra_data().size();
    system_config.sample_rate = config.samples_per_second();
    system_config.channels = config.channels();
    system_config.skip_manual_trim = !config.should_discard_decoder_delay();
    decoder_ = system_codecs::CreateDecoder(system_config);
  }
  if (!decoder_) {
    state_ = State::kUninitialized;
    std::move(bound_init_cb).Run(DecoderStatus::Codes::kUnsupportedConfig);
    return;
  }

  config_ = config;
  ResetTimestampState();
  output_cb_ = BindIfNeeded(output_cb);
  state_ = State::kNormal;
  std::move(bound_init_cb).Run(DecoderStatus::Codes::kOk);
}

void SystemAudioDecoder::Decode(scoped_refptr<DecoderBuffer> buffer,
                                DecodeCB decode_cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_NE(state_, State::kUninitialized);
  DecodeCB bound_decode_cb = BindIfNeeded(std::move(decode_cb));

  if (state_ == State::kError) {
    std::move(bound_decode_cb).Run(DecoderStatus::Codes::kFailed);
    return;
  }
  if (state_ == State::kDecodeFinished) {
    std::move(bound_decode_cb).Run(DecoderStatus::Codes::kOk);
    return;
  }
  if (!buffer->end_of_stream()) {
    if (buffer->timestamp() == kNoTimestamp) {
      std::move(bound_decode_cb).Run(DecoderStatus::Codes::kFailed);
      return;
    }
    if (buffer->is_encrypted()) {
      std::move(bound_decode_cb)
          .Run(DecoderStatus::Codes::kUnsupportedEncryptionMode);
      return;
    }
  }

  if (!DecodeBuffer(*buffer)) {
    state_ = State::kError;
    std::move(bound_decode_cb).Run(DecoderStatus::Codes::kFailed);
    return;
  }
  if (buffer->end_of_stream()) {
    state_ = State::kDecodeFinished;
  }
  std::move(bound_decode_cb).Run(DecoderStatus::Codes::kOk);
}

void SystemAudioDecoder::Reset(base::OnceClosure closure) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (decoder_) {
    decoder_->Flush();
    state_ = State::kNormal;
    ResetTimestampState();
  }
  if (mode_ == ExecutionMode::kAsynchronous) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, std::move(closure));
  } else {
    std::move(closure).Run();
  }
}

bool SystemAudioDecoder::DecodeBuffer(const DecoderBuffer& buffer) {
  base::span<const uint8_t> data;
  int64_t pts_us = 0;
  if (!buffer.end_of_stream()) {
    if (buffer.size() == 0) {
      // Sent on, an empty packet would end the stream.
      return true;
    }
    data = base::span(buffer);
    pts_us = buffer.timestamp().InMicroseconds();
  }

  bool decoded = false;
  for (bool sent = false, receiving = true; !sent || receiving;) {
    if (!sent) {
      const system_codecs::Result result =
          decoder_->Send(data.data(), data.size(), pts_us);
      if (result == system_codecs::Result::kNoMemory ||
          result == system_codecs::Result::kError) {
        MEDIA_LOG(ERROR, media_log_)
            << "Failed to send audio packet for decoding: "
            << buffer.AsHumanReadableString();
        return false;
      }
      sent = result != system_codecs::Result::kAgain;
    }

    std::unique_ptr<system_codecs::Frame> frame;
    switch (decoder_->Receive(&frame)) {
      case system_codecs::Result::kOk:
        if (!Output(buffer, *frame)) {
          return false;
        }
        decoded = true;
        break;
      case system_codecs::Result::kAgain:
        if (!sent) {
          // Neither takes a packet nor gives a frame: against FFmpeg's rules.
          return false;
        }
        receiving = false;
        break;
      case system_codecs::Result::kEnd:
        receiving = false;
        break;
      case system_codecs::Result::kNoMemory:
        return false;
      case system_codecs::Result::kError:
        // As FFmpegAudioDecoder: a damaged block is skipped, not fatal.
        MEDIA_LOG(DEBUG, media_log_) << "Failed to decode an audio buffer at "
                                     << buffer.AsHumanReadableString();
        receiving = false;
        break;
    }
  }

  if (!decoded && !buffer.end_of_stream()) {
    // The helper still has to see the packet's discard padding.
    discard_helper_->ProcessBuffers(
        AudioDiscardHelper::TimeInfo::FromBuffer(buffer), nullptr);
  }
  return true;
}

bool SystemAudioDecoder::Output(const DecoderBuffer& buffer,
                                const system_codecs::Frame& frame) {
  if (frame.channels > limits::kMaxChannels ||
      frame.sample_rate < limits::kMinSampleRate ||
      frame.sample_rate > limits::kMaxSampleRate) {
    return false;
  }

  // AAC only shows its real rate and channels once decoded (HE-AAC doubles the
  // stated rate, parametric stereo turns one channel into two).
  const ChannelLayout layout =
      config_.channel_layout() == CHANNEL_LAYOUT_DISCRETE
          ? CHANNEL_LAYOUT_DISCRETE
          : ToChannelLayout(frame.channel_mask, frame.channels);
  const bool rate_changed = frame.sample_rate != config_.samples_per_second();
  if (rate_changed || frame.channels != config_.channels() ||
      layout != config_.channel_layout()) {
    const bool discard_delay = config_.should_discard_decoder_delay();
    config_.Initialize(config_.codec(), config_.sample_format(),
                       {layout, frame.channels}, frame.sample_rate,
                       config_.extra_data(), config_.encryption_scheme(),
                       config_.seek_preroll(), config_.codec_delay());
    if (!discard_delay) {
      config_.disable_discard_decoder_delay();
    }
    if (rate_changed) {
      ResetTimestampState();
    }
  }

  std::vector<base::span<const uint8_t>> channels;
  channels.reserve(frame.channels);
  for (int i = 0; i < frame.channels; ++i) {
    // SAFETY: planar float, |samples| values for each of |channels| pointers.
    channels.push_back(UNSAFE_BUFFERS(base::span<const uint8_t>(
        frame.channel_data[i],
        static_cast<size_t>(frame.samples) * sizeof(float))));
  }
  scoped_refptr<AudioBuffer> output = AudioBuffer::CopyFrom(
      kSampleFormatPlanarF32, layout, frame.channels, frame.sample_rate,
      frame.samples, channels, kNoTimestamp, pool_);
  if (discard_helper_->ProcessBuffers(
          AudioDiscardHelper::TimeInfo::FromBuffer(buffer), output.get())) {
    output_cb_.Run(std::move(output));
  }
  return true;
}

void SystemAudioDecoder::ResetTimestampState() {
  discard_helper_ = std::make_unique<AudioDiscardHelper>(
      config_.samples_per_second(), config_.codec_delay(),
      /*delayed_discard=*/false);
  discard_helper_->Reset(config_.codec_delay());
}

}  // namespace media
