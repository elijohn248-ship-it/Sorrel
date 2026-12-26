// Copyright 2026 The Aureo Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_SYSTEM_CODECS_BACKEND_H_
#define MEDIA_SYSTEM_CODECS_BACKEND_H_

#include <memory>

#include "media/system_codecs/system_codecs.h"

namespace media::system_codecs {

// The code for one FFmpeg major version, built against that version's headers.
class Backend {
 public:
  virtual ~Backend() = default;
  virtual bool Has(CodecId codec) const = 0;
  virtual std::unique_ptr<Decoder> Create(const Config& config) const = 0;
};

// Each returns null when a needed function is missing or the loaded libraries
// are not the versions the code was built for.
using BackendFactory = std::unique_ptr<Backend> (*)(void* avcodec,
                                                    void* avutil);
std::unique_ptr<Backend> CreateBackend58(void* avcodec, void* avutil);
std::unique_ptr<Backend> CreateBackend59(void* avcodec, void* avutil);
std::unique_ptr<Backend> CreateBackend60(void* avcodec, void* avutil);
std::unique_ptr<Backend> CreateBackend61(void* avcodec, void* avutil);
std::unique_ptr<Backend> CreateBackend62(void* avcodec, void* avutil);

}  // namespace media::system_codecs

#endif  // MEDIA_SYSTEM_CODECS_BACKEND_H_
