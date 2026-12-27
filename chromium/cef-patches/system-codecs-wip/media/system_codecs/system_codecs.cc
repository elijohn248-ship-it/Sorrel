// Copyright 2026 The Aureo Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/system_codecs/system_codecs.h"

#include <dlfcn.h>

#include <atomic>
#include <string>

#include "media/system_codecs/backend.h"

namespace media::system_codecs {

namespace {

struct Version {
  int avcodec;
  int avutil;
  BackendFactory create;
};

// Newest first. A version not listed here is not tried: its structures are
// unknown.
constexpr Version kVersions[] = {
    {62, 60, &CreateBackend62}, {61, 59, &CreateBackend61},
    {60, 58, &CreateBackend60}, {59, 57, &CreateBackend59},
    {58, 56, &CreateBackend58},
};

// Where Linux distributions put libraries. Full paths, so that neither
// LD_LIBRARY_PATH nor the browser's own folder is searched.
constexpr const char* kFolders[] = {
#if defined(__x86_64__)
    "/usr/lib/x86_64-linux-gnu/",
#elif defined(__aarch64__)
    "/usr/lib/aarch64-linux-gnu/",
#endif
    "/usr/lib64/",
    "/usr/lib/",
};

bool g_preloaded = false;
const Backend* g_backend = nullptr;  // Never freed: decoders outlive callers.
bool g_has_h264 = false;
bool g_has_aac = false;
std::atomic<bool> g_refused{false};

std::unique_ptr<Backend> Open(const std::string& folder,
                              const Version& version) {
  const std::string util =
      folder + "libavutil.so." + std::to_string(version.avutil);
  const std::string codec =
      folder + "libavcodec.so." + std::to_string(version.avcodec);
  // RTLD_LOCAL keeps the names out of everyone else's sight. Nothing is left
  // to bind later, when the sandbox would refuse it.
  void* avutil = dlopen(util.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (!avutil) {
    return nullptr;
  }
  void* avcodec = dlopen(codec.c_str(), RTLD_NOW | RTLD_LOCAL);
  std::unique_ptr<Backend> backend =
      avcodec ? version.create(avcodec, avutil) : nullptr;
  if (backend && (backend->Has(CodecId::kH264) || backend->Has(CodecId::kAac))) {
    return backend;
  }
  if (avcodec) {
    dlclose(avcodec);
  }
  dlclose(avutil);
  return nullptr;
}

}  // namespace

void Preload() {
  if (g_preloaded) {
    return;
  }
  g_preloaded = true;
  for (const Version& version : kVersions) {
    for (const char* folder : kFolders) {
      if (std::unique_ptr<Backend> backend = Open(folder, version)) {
        g_has_h264 = backend->Has(CodecId::kH264);
        g_has_aac = backend->Has(CodecId::kAac);
        g_backend = backend.release();
        return;
      }
    }
  }
}

bool IsAvailable(CodecId codec) {
  return codec == CodecId::kH264 ? g_has_h264 : g_has_aac;
}

std::unique_ptr<Decoder> CreateDecoder(const Config& config) {
  return IsAvailable(config.codec) ? g_backend->Create(config) : nullptr;
}

void NoteRefusal() {
  g_refused.store(true, std::memory_order_relaxed);
}

bool TakeRefusal() {
  return g_refused.exchange(false, std::memory_order_relaxed);
}

}  // namespace media::system_codecs
