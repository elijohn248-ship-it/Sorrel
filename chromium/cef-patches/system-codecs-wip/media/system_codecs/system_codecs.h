// Copyright 2026 The Aureo Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// H.264 and AAC decoding through the FFmpeg already installed on the computer.
// Aureo ships neither decoder. The library is opened once, before the sandbox
// closes, from system folders only, and is never downloaded.

#ifndef MEDIA_SYSTEM_CODECS_SYSTEM_CODECS_H_
#define MEDIA_SYSTEM_CODECS_SYSTEM_CODECS_H_

#include <stddef.h>
#include <stdint.h>

#include <memory>

namespace media::system_codecs {

enum class CodecId { kH264, kAac };

enum class PixelFormat {
  kUnsupported,
  kI420,
  kI422,
  kI444,
  kI420P10,
  kI422P10,
  kI444P10,
};

enum class Result { kOk, kAgain, kEnd, kNoMemory, kError };

struct Config {
  CodecId codec = CodecId::kH264;
  const uint8_t* extra_data = nullptr;
  size_t extra_data_size = 0;
  // Video only.
  int threads = 1;
  bool low_delay = false;
  // Audio only.
  int sample_rate = 0;
  int channels = 0;
  bool skip_manual_trim = false;
};

// One decoded picture or block of sound. The pointers stay valid, and may be
// read and released on any thread, until the Frame is destroyed.
class Frame {
 public:
  virtual ~Frame() = default;

  int64_t pts_us = 0;

  // Video. Colour values are the ISO/IEC 23091 numbers.
  PixelFormat pixel_format = PixelFormat::kUnsupported;
  const uint8_t* planes[3] = {};
  int strides[3] = {};
  int width = 0;
  int height = 0;
  int crop_left = 0;
  int crop_top = 0;
  int crop_right = 0;
  int crop_bottom = 0;
  int sar_num = 0;
  int sar_den = 1;
  int primaries = 2;
  int transfer = 2;
  int matrix = 2;
  // 0 not stated, 1 limited, 2 full.
  int range = 0;

  // Audio: planar 32-bit float, one pointer per channel.
  const uint8_t* const* channel_data = nullptr;
  int channels = 0;
  // Speaker mask in FFmpeg's (and WAVE's) bit order; 0 when not stated.
  uint64_t channel_mask = 0;
  int sample_rate = 0;
  int samples = 0;
};

class Decoder {
 public:
  virtual ~Decoder() = default;
  // |data| null ends the stream. |data| needs no padding.
  virtual Result Send(const uint8_t* data, size_t size, int64_t pts_us) = 0;
  virtual Result Receive(std::unique_ptr<Frame>* frame) = 0;
  virtual void Flush() = 0;
};

// Opens the library. Call once, before the sandbox closes and before threads
// start. Later calls do nothing.
void Preload();

// False unless Preload() found a supported library with this decoder in it.
bool IsAvailable(CodecId codec);

// Null when the decoder is missing or refuses |config|.
std::unique_ptr<Decoder> CreateDecoder(const Config& config);

// A page was refused H.264 or AAC only because this computer lacks them.
void NoteRefusal();
// True once after each such refusal.
bool TakeRefusal();

}  // namespace media::system_codecs

#endif  // MEDIA_SYSTEM_CODECS_SYSTEM_CODECS_H_
