// Copyright 2026 The Aureo Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/filters/system_video_decoder.h"

#include <utility>

#include "base/bits.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "media/base/decoder_buffer.h"
#include "media/base/media_log.h"
#include "media/base/video_aspect_ratio.h"
#include "media/base/video_frame.h"
#include "media/base/video_util.h"

namespace media {

namespace {

VideoPixelFormat ToVideoPixelFormat(system_codecs::PixelFormat format) {
  switch (format) {
    case system_codecs::PixelFormat::kI420:
      return PIXEL_FORMAT_I420;
    case system_codecs::PixelFormat::kI422:
      return PIXEL_FORMAT_I422;
    case system_codecs::PixelFormat::kI444:
      return PIXEL_FORMAT_I444;
    case system_codecs::PixelFormat::kI420P10:
      return PIXEL_FORMAT_YUV420P10;
    case system_codecs::PixelFormat::kI422P10:
      return PIXEL_FORMAT_YUV422P10;
    case system_codecs::PixelFormat::kI444P10:
      return PIXEL_FORMAT_YUV444P10;
    case system_codecs::PixelFormat::kUnsupported:
      return PIXEL_FORMAT_UNKNOWN;
  }
}

}  // namespace

SystemVideoDecoder::SystemVideoDecoder(std::unique_ptr<MediaLog> media_log)
    : media_log_(std::move(media_log)) {
  DETACH_FROM_SEQUENCE(sequence_checker_);
}

SystemVideoDecoder::~SystemVideoDecoder() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

VideoDecoderType SystemVideoDecoder::GetDecoderType() const {
  return VideoDecoderType::kFFmpeg;
}

void SystemVideoDecoder::Initialize(const VideoDecoderConfig& config,
                                    bool low_delay,
                                    CdmContext* /* cdm_context */,
                                    InitCB init_cb,
                                    const OutputCB& output_cb,
                                    const WaitingCB& /* waiting_cb */) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(config.IsValidConfig());
  DCHECK(output_cb);

  InitCB bound_init_cb = base::BindPostTaskToCurrentDefault(std::move(init_cb));
  if (config.is_encrypted()) {
    std::move(bound_init_cb)
        .Run(DecoderStatus::Codes::kUnsupportedEncryptionMode);
    return;
  }

  decoder_.reset();
  hdr_metadata_reordering_map_.Clear();
  if (config.codec() == VideoCodec::kH264) {
    system_codecs::Config system_config;
    system_config.codec = system_codecs::CodecId::kH264;
    system_config.extra_data = config.extra_data().data();
    system_config.extra_data_size = config.extra_data().size();
    // The same scale as FFmpegVideoDecoder: three threads for 1080p.
    system_config.threads = VideoDecoder::GetRecommendedThreadCount(
        config.coded_size().width() * config.coded_size().height() * 3 / 1920 /
        1080);
    system_config.low_delay = low_delay;
    decoder_ = system_codecs::CreateDecoder(system_config);
  }
  if (!decoder_) {
    state_ = State::kUninitialized;
    std::move(bound_init_cb).Run(DecoderStatus::Codes::kUnsupportedConfig);
    return;
  }

  config_ = config;
  output_cb_ = output_cb;
  state_ = State::kNormal;
  std::move(bound_init_cb).Run(DecoderStatus::Codes::kOk);
}

void SystemVideoDecoder::Decode(scoped_refptr<DecoderBuffer> buffer,
                                DecodeCB decode_cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(buffer);
  CHECK_NE(state_, State::kUninitialized);

  DecodeCB bound_decode_cb =
      base::BindPostTaskToCurrentDefault(std::move(decode_cb));
  if (state_ == State::kError) {
    std::move(bound_decode_cb).Run(error_status_);
    return;
  }
  if (state_ == State::kDecodeFinished) {
    std::move(bound_decode_cb).Run(DecoderStatus::Codes::kOk);
    return;
  }

  const DecoderStatus::Codes status = DecodeBuffer(*buffer);
  if (status != DecoderStatus::Codes::kOk) {
    state_ = State::kError;
    error_status_ = status;
  } else if (buffer->end_of_stream()) {
    state_ = State::kDecodeFinished;
  }
  std::move(bound_decode_cb).Run(status);
}

void SystemVideoDecoder::Reset(base::OnceClosure closure) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (decoder_) {
    decoder_->Flush();
    state_ = State::kNormal;
  }
  hdr_metadata_reordering_map_.Clear();
  error_status_ = DecoderStatus::Codes::kFailed;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
                                                           std::move(closure));
}

DecoderStatus::Codes SystemVideoDecoder::DecodeBuffer(
    const DecoderBuffer& buffer) {
  base::span<const uint8_t> data;
  int64_t pts_us = 0;
  if (!buffer.end_of_stream()) {
    hdr_metadata_reordering_map_.Insert(buffer);
    data = base::span(buffer);
    pts_us = buffer.timestamp().InMicroseconds();
  }

  for (bool sent = false;;) {
    if (!sent) {
      const system_codecs::Result result =
          decoder_->Send(data.data(), data.size(), pts_us);
      if (result == system_codecs::Result::kNoMemory) {
        return DecoderStatus::Codes::kOutOfMemory;
      }
      if (result == system_codecs::Result::kError) {
        MEDIA_LOG(ERROR, media_log_)
            << "Failed to send video packet for decoding: "
            << buffer.AsHumanReadableString();
        return DecoderStatus::Codes::kFailed;
      }
      sent = result != system_codecs::Result::kAgain;
    }

    std::unique_ptr<system_codecs::Frame> frame;
    switch (decoder_->Receive(&frame)) {
      case system_codecs::Result::kOk:
        if (!Output(std::move(frame))) {
          return DecoderStatus::Codes::kFailed;
        }
        break;
      case system_codecs::Result::kAgain:
        if (!sent) {
          // Neither takes a packet nor gives a frame: against FFmpeg's rules.
          return DecoderStatus::Codes::kFailed;
        }
        return DecoderStatus::Codes::kOk;
      case system_codecs::Result::kEnd:
        return DecoderStatus::Codes::kOk;
      case system_codecs::Result::kNoMemory:
        return DecoderStatus::Codes::kOutOfMemory;
      case system_codecs::Result::kError:
        MEDIA_LOG(DEBUG, media_log_) << "Failed to decode a video frame at "
                                     << buffer.AsHumanReadableString();
        return DecoderStatus::Codes::kFailed;
    }
  }
}

bool SystemVideoDecoder::Output(std::unique_ptr<system_codecs::Frame> frame) {
  const VideoPixelFormat format = ToVideoPixelFormat(frame->pixel_format);
  const gfx::Rect visible_rect(frame->crop_left, frame->crop_top,
                               frame->width - frame->crop_left -
                                   frame->crop_right,
                               frame->height - frame->crop_top -
                                   frame->crop_bottom);
  if (format == PIXEL_FORMAT_UNKNOWN || visible_rect.IsEmpty()) {
    return false;
  }

  VideoAspectRatio aspect_ratio = config_.aspect_ratio();
  if (!aspect_ratio.IsValid() && frame->sar_num > 0) {
    aspect_ratio = VideoAspectRatio::PAR(frame->sar_num, frame->sar_den);
  }

  // H.264 is stored in 16 by 16 blocks, so FFmpeg's planes always have the
  // extra row and column that an odd size needs.
  const gfx::Size coded_size(base::bits::AlignUp(frame->width, 2),
                             base::bits::AlignUp(frame->height, 2));
  auto plane = [&](size_t i) {
    const size_t stride = UNSAFE_BUFFERS(frame->strides[i]);
    const size_t rows =
        VideoFrame::Rows(i, format, coded_size.height());
    // SAFETY: FFmpeg allocates at least |stride| bytes for each of |rows|.
    return UNSAFE_BUFFERS(
        base::span<const uint8_t>(frame->planes[i], stride * rows));
  };
  const base::TimeDelta timestamp = base::Microseconds(frame->pts_us);
  scoped_refptr<VideoFrame> video_frame = VideoFrame::WrapExternalYuvData(
      format, coded_size, visible_rect,
      aspect_ratio.GetNaturalSize(visible_rect), frame->strides[0],
      frame->strides[1], frame->strides[2], plane(0), plane(1), plane(2),
      timestamp);
  if (!video_frame) {
    return false;
  }

  // The same choices as FFmpegVideoDecoder::OnNewFrame().
  constexpr int kUnspecified = 2;
  constexpr int kMatrixRgb = 0;
  const bool full_range = frame->range == 2;
  gfx::ColorSpace color_space;
  if (frame->matrix == kMatrixRgb && VideoPixelFormatToChromaSampling(format) !=
                                         VideoChromaSampling::k444) {
    color_space = gfx::ColorSpace::CreateREC709();
  } else if (frame->primaries != kUnspecified ||
             frame->transfer != kUnspecified || frame->matrix != kUnspecified) {
    color_space =
        VideoColorSpace(frame->primaries, frame->transfer, frame->matrix,
                        full_range
                            ? gfx::ColorSpace::RangeID::FULL
                            : gfx::ColorSpace::RangeID::LIMITED)
            .ToGfxColorSpace();
  } else if (full_range) {
    color_space = gfx::ColorSpace::CreateJpeg();
  }
  video_frame->set_color_space(color_space.IsValid()
                                   ? color_space
                                   : config_.color_space_info().ToGfxColorSpace());

  gfx::HDRMetadata hdr_metadata = config_.hdr_metadata();
  hdr_metadata_reordering_map_.MergeAndEraseMetadataForTimestamp(timestamp,
                                                                 hdr_metadata);
  video_frame->set_hdr_metadata(hdr_metadata);
  video_frame->metadata().power_efficient = false;
  // The picture's memory belongs to |frame| and goes when the last user of
  // |video_frame| does, on whichever thread that is.
  video_frame->AddDestructionObserver(base::BindOnce(
      [](std::unique_ptr<system_codecs::Frame>) {}, std::move(frame)));
  output_cb_.Run(std::move(video_frame));
  return true;
}

}  // namespace media
