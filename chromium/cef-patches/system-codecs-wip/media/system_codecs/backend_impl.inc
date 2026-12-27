// Copyright 2026 The Aureo Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Included once per FFmpeg major version by backend_NN.cc, which defines
// SYSTEM_CODECS_VERSION. Only that version's own headers are on the include
// path. Structures are always allocated by FFmpeg itself, never by size here.

#include <dlfcn.h>
#include <limits.h>
#include <string.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/opt.h>
}

#include "media/system_codecs/backend.h"

#if LIBAVCODEC_VERSION_MAJOR != SYSTEM_CODECS_VERSION
#error "Wrong FFmpeg headers for this file"
#endif

#define SYSTEM_CODECS_JOIN2(a, b) a##b
#define SYSTEM_CODECS_JOIN(a, b) SYSTEM_CODECS_JOIN2(a, b)

namespace media::system_codecs {
namespace SYSTEM_CODECS_JOIN(v, SYSTEM_CODECS_VERSION) {
namespace {

#define SYSTEM_CODECS_AVCODEC(X) \
  X(avcodec_version)             \
  X(avcodec_find_decoder_by_name)\
  X(avcodec_alloc_context3)      \
  X(avcodec_free_context)        \
  X(avcodec_open2)               \
  X(avcodec_send_packet)         \
  X(avcodec_receive_frame)       \
  X(avcodec_flush_buffers)       \
  X(av_packet_alloc)             \
  X(av_packet_free)

#define SYSTEM_CODECS_AVUTIL(X) \
  X(avutil_version)             \
  X(av_frame_alloc)             \
  X(av_frame_free)              \
  X(av_mallocz)                 \
  X(av_strdup)                  \
  X(av_log_set_level)

struct Api {
#define SYSTEM_CODECS_MEMBER(name) decltype(&::name) name = nullptr;
  SYSTEM_CODECS_AVCODEC(SYSTEM_CODECS_MEMBER)
  SYSTEM_CODECS_AVUTIL(SYSTEM_CODECS_MEMBER)
#undef SYSTEM_CODECS_MEMBER

  bool Load(void* avcodec, void* avutil) {
#define SYSTEM_CODECS_LOAD(library, symbol)                           \
  symbol = reinterpret_cast<decltype(symbol)>(dlsym(library, #symbol)); \
  if (!symbol) {                                                      \
    return false;                                                     \
  }
#define SYSTEM_CODECS_LOAD_CODEC(name) SYSTEM_CODECS_LOAD(avcodec, name)
#define SYSTEM_CODECS_LOAD_UTIL(name) SYSTEM_CODECS_LOAD(avutil, name)
    SYSTEM_CODECS_AVCODEC(SYSTEM_CODECS_LOAD_CODEC)
    SYSTEM_CODECS_AVUTIL(SYSTEM_CODECS_LOAD_UTIL)
#undef SYSTEM_CODECS_LOAD_CODEC
#undef SYSTEM_CODECS_LOAD_UTIL
#undef SYSTEM_CODECS_LOAD
    // Structures only ever grow at the end within a major version, so a
    // library at least as new as these headers has every field used here.
    const unsigned codec = avcodec_version();
    const unsigned util = avutil_version();
    return (codec >> 16) == LIBAVCODEC_VERSION_MAJOR &&
           codec >= AV_VERSION_INT(LIBAVCODEC_VERSION_MAJOR,
                                   SYSTEM_CODECS_MIN_AVCODEC_MINOR, 0) &&
           (util >> 16) == LIBAVUTIL_VERSION_MAJOR &&
           util >= AV_VERSION_INT(LIBAVUTIL_VERSION_MAJOR,
                                  SYSTEM_CODECS_MIN_AVUTIL_MINOR, 0);
  }
};

PixelFormat ToPixelFormat(int format) {
  switch (format) {
    case AV_PIX_FMT_YUV420P:
    case AV_PIX_FMT_YUVJ420P:
      return PixelFormat::kI420;
    case AV_PIX_FMT_YUV422P:
    case AV_PIX_FMT_YUVJ422P:
      return PixelFormat::kI422;
    case AV_PIX_FMT_YUV444P:
    case AV_PIX_FMT_YUVJ444P:
      return PixelFormat::kI444;
    case AV_PIX_FMT_YUV420P10LE:
      return PixelFormat::kI420P10;
    case AV_PIX_FMT_YUV422P10LE:
      return PixelFormat::kI422P10;
    case AV_PIX_FMT_YUV444P10LE:
      return PixelFormat::kI444P10;
    default:
      return PixelFormat::kUnsupported;
  }
}

Result ToResult(int error) {
  if (error >= 0) {
    return Result::kOk;
  }
  if (error == AVERROR(EAGAIN)) {
    return Result::kAgain;
  }
  if (error == AVERROR_EOF) {
    return Result::kEnd;
  }
  return error == AVERROR(ENOMEM) ? Result::kNoMemory : Result::kError;
}

class FrameImpl final : public Frame {
 public:
  // |api| belongs to the backend, which is never destroyed.
  FrameImpl(const Api* api, AVFrame* frame) : api_(api), frame_(frame) {}
  FrameImpl(const FrameImpl&) = delete;
  FrameImpl& operator=(const FrameImpl&) = delete;
  ~FrameImpl() override { api_->av_frame_free(&frame_); }

  bool ReadVideo() {
    const AVFrame& f = *frame_;
    pixel_format = ToPixelFormat(f.format);
    if (pixel_format == PixelFormat::kUnsupported || !f.data[0] ||
        !f.data[1] || !f.data[2] || f.linesize[0] <= 0 ||
        f.linesize[1] <= 0 || f.linesize[2] <= 0) {
      return false;
    }
    for (int i = 0; i < 3; ++i) {
      planes[i] = f.data[i];
      strides[i] = f.linesize[i];
    }
    if (f.crop_left > INT_MAX || f.crop_top > INT_MAX ||
        f.crop_right > INT_MAX || f.crop_bottom > INT_MAX) {
      return false;
    }
    pts_us = f.pts;
    width = f.width;
    height = f.height;
    crop_left = static_cast<int>(f.crop_left);
    crop_top = static_cast<int>(f.crop_top);
    crop_right = static_cast<int>(f.crop_right);
    crop_bottom = static_cast<int>(f.crop_bottom);
    sar_num = f.sample_aspect_ratio.num;
    sar_den = f.sample_aspect_ratio.den;
    primaries = f.color_primaries;
    transfer = f.color_trc;
    matrix = f.colorspace;
    range = f.color_range == AVCOL_RANGE_JPEG   ? 2
            : f.color_range == AVCOL_RANGE_MPEG ? 1
                                                : 0;
    if (f.format == AV_PIX_FMT_YUVJ420P || f.format == AV_PIX_FMT_YUVJ422P ||
        f.format == AV_PIX_FMT_YUVJ444P) {
      range = 2;
    }
    return true;
  }

  bool ReadAudio() {
    const AVFrame& f = *frame_;
    if (f.format != AV_SAMPLE_FMT_FLTP || !f.extended_data ||
        f.nb_samples <= 0) {
      return false;
    }
    pts_us = f.pts;
    channel_data = f.extended_data;
    sample_rate = f.sample_rate;
    samples = f.nb_samples;
#if SYSTEM_CODECS_VERSION >= 60
    channels = f.ch_layout.nb_channels;
    channel_mask =
        f.ch_layout.order == AV_CHANNEL_ORDER_NATIVE ? f.ch_layout.u.mask : 0;
#else
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    channels = f.channels;
    channel_mask = f.channel_layout;
#pragma GCC diagnostic pop
#endif
    return channels > 0;
  }

 private:
  const Api* const api_;
  AVFrame* frame_;
};

class DecoderImpl final : public Decoder {
 public:
  explicit DecoderImpl(const Api* api) : api_(api) {}
  DecoderImpl(const DecoderImpl&) = delete;
  DecoderImpl& operator=(const DecoderImpl&) = delete;
  ~DecoderImpl() override {
    api_->av_packet_free(&packet_);
    api_->avcodec_free_context(&context_);
  }

  bool Open(const Config& config) {
    const bool video = config.codec == CodecId::kH264;
    const char* const name = video ? "h264" : "aac";
    const AVCodec* codec = api_->avcodec_find_decoder_by_name(name);
    if (!codec) {
      return false;
    }
    video_ = video;
    packet_ = api_->av_packet_alloc();
    context_ = api_->avcodec_alloc_context3(codec);
    if (!packet_ || !context_) {
      return false;
    }
    if (config.extra_data_size) {
      if (config.extra_data_size > INT_MAX - AV_INPUT_BUFFER_PADDING_SIZE) {
        return false;
      }
      context_->extradata = static_cast<uint8_t*>(api_->av_mallocz(
          config.extra_data_size + AV_INPUT_BUFFER_PADDING_SIZE));
      if (!context_->extradata) {
        return false;
      }
      memcpy(context_->extradata, config.extra_data, config.extra_data_size);
      context_->extradata_size = static_cast<int>(config.extra_data_size);
    }
    // As Chromium does for its own copy: nothing but this decoder, and stop at
    // the first error instead of guessing (https://crbug.com/379418979).
    context_->codec_whitelist = api_->av_strdup(name);
    context_->err_recognition |= AV_EF_EXPLODE;
    context_->pkt_timebase = AVRational{1, 1000000};
    if (video) {
      context_->thread_count = config.threads;
      context_->thread_type =
          FF_THREAD_SLICE | (config.low_delay ? 0 : FF_THREAD_FRAME);
    } else {
      context_->sample_rate = config.sample_rate;
#if SYSTEM_CODECS_VERSION >= 60
      context_->ch_layout.nb_channels = config.channels;
#else
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
      context_->channels = config.channels;
#pragma GCC diagnostic pop
#endif
      if (config.skip_manual_trim) {
        context_->flags2 |= AV_CODEC_FLAG2_SKIP_MANUAL;
      }
    }
    return api_->avcodec_open2(context_, codec, nullptr) >= 0;
  }

  Result Send(const uint8_t* data, size_t size, int64_t pts_us) override {
    if (size > INT_MAX - AV_INPUT_BUFFER_PADDING_SIZE) {
      return Result::kError;
    }
    // A packet without a reference-counted buffer is copied, with FFmpeg's own
    // padding, inside avcodec_send_packet().
    packet_->data = const_cast<uint8_t*>(data);
    packet_->size = static_cast<int>(size);
    packet_->pts = pts_us;
    const int error = api_->avcodec_send_packet(context_, packet_);
    packet_->data = nullptr;
    packet_->size = 0;
    return ToResult(error);
  }

  Result Receive(std::unique_ptr<Frame>* out) override {
    AVFrame* frame = api_->av_frame_alloc();
    if (!frame) {
      return Result::kNoMemory;
    }
    auto result = std::make_unique<FrameImpl>(api_, frame);
    const int error = api_->avcodec_receive_frame(context_, frame);
    if (error < 0) {
      return ToResult(error);
    }
    if (!(video_ ? result->ReadVideo() : result->ReadAudio())) {
      return Result::kError;
    }
    *out = std::move(result);
    return Result::kOk;
  }

  void Flush() override { api_->avcodec_flush_buffers(context_); }

 private:
  const Api* const api_;
  AVCodecContext* context_ = nullptr;
  AVPacket* packet_ = nullptr;
  bool video_ = false;
};

class BackendImpl final : public Backend {
 public:
  bool Load(void* avcodec, void* avutil) {
    if (!api_.Load(avcodec, avutil)) {
      return false;
    }
    // This private copy must not write page-controlled text to the terminal.
    api_.av_log_set_level(AV_LOG_QUIET);
    return true;
  }
  bool Has(CodecId codec) const override {
    // FFmpeg's own decoders by name, and really opened: some systems ship a
    // library without them, with a wrapper around something else, or with one
    // that is listed but refuses to start. One thread starts no threads.
    Config config;
    config.codec = codec;
    config.sample_rate = 44100;
    config.channels = 2;
    return Create(config) != nullptr;
  }
  std::unique_ptr<Decoder> Create(const Config& config) const override {
    auto decoder = std::make_unique<DecoderImpl>(&api_);
    return decoder->Open(config) ? std::move(decoder) : nullptr;
  }

 private:
  Api api_;
};

}  // namespace
}  // namespace SYSTEM_CODECS_JOIN(v,SYSTEM_CODECS_VERSION)

std::unique_ptr<Backend> SYSTEM_CODECS_JOIN(CreateBackend,
                                            SYSTEM_CODECS_VERSION)(
    void* avcodec,
    void* avutil) {
  auto backend = std::make_unique<
      SYSTEM_CODECS_JOIN(v, SYSTEM_CODECS_VERSION)::BackendImpl>();
  return backend->Load(avcodec, avutil) ? std::move(backend) : nullptr;
}

}  // namespace media::system_codecs
