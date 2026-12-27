# System H.264/AAC decoders for Linux: work in progress (2026-12-26)

Nothing here is built into the engine or used by Aureo yet. Paths match the Chromium tree
(`cef-build/dl/chromium/src`), which holds the same new files, not yet listed in any BUILD.gn.

## Done
- `media/system_codecs/`: opens the installed libavcodec 58-62 by full path from system folders, one
  file per version built against that version's headers. Unlisted versions are not tried.
- `test/shim_test.cc`, run outside Chromium with address and undefined-behaviour checks: identical
  H.264 pictures and matching AAC energy on test builds of 58-62; the installed Ubuntu 60 matched too.
  Damaged input did not crash. An older 58 (58.91) is rejected. Steam's 62 lists `h264` but cannot
  open it, so availability is decided by really opening each decoder.

## Written, never compiled
- `media/filters/system_video_decoder.*`, `system_audio_decoder.*`.
- `Preload()`'s folder search has only been compiled, not run.

## Left
1. GN: a `use_system_codecs` argument and build flag; the new targets; per-version headers copied by a
   script. `media/BUILD.gn` asserts that `proprietary_codecs` and the "Chromium" FFmpeg branding are
   incompatible, so that assert needs an exception.
2. Build arguments: the audit's four, plus `enable_platform_hevc=false` and
   `enable_hevc_parser_and_hw_decoder=false` (on by default on Linux with `proprietary_codecs`).
3. Hooks: `default_decoder_factory.cc`; `audio_file_reader.cc` (Web Audio); `supported_types.cc`
   (truthful claims, `NoteRefusal`); `PreSandboxInit()` (not in the unsandboxed zygote);
   `ffmpeg_common.cc` (AAC has no sample format without a bundled decoder: use planar float).
4. Plain `.aac` files: the FFmpeg AAC demuxer and parser (no decoder) in the Chromium configuration.
5. Refusal signal for a missing codec or Widevine: Blink frame client, RenderFrameObserver, then a CEF
   process message. Page scripts cannot send it. Then Aureo's offer to open the backup browser.
6. Package as a CEF patch on a new CEF branch whose name keeps `birch-transparent-ui`; full build
   (about 2 hours); every check in the audit's A1; docs, `PARITY.md`, `PROGRESS.md`.

## Inputs, outside the repository
`cef-build/ffmpeg-headers/`: ffmpeg 4.4, 5.1, 6.1, 7.1 and 8.0 from ffmpeg.org, plus test-only
libraries in `testlibs/` (4.4 and 5.1 needed `--disable-inline-asm`). Archive SHA-256:
    06b10a183ce5371f915c6bb15b7b1fffbe046e8275099c96affc29e17645d909  v4.4/ffmpeg-4.4.tar.xz
    55eb6aab5ee235550fa54a33eaf8bf1b4ec66c01453182b12f6a993d75698b03  v5.1/ffmpeg-5.1.tar.xz
    488c76e57dd9b3bee901f71d5c95eaf1db4a5a31fe46a28654e837144207c270  v6.1/ffmpeg-6.1.tar.xz
    40973d44970dbc83ef302b0609f2e74982be2d85916dd2ee7472d30678a7abe6  v7.1/ffmpeg-7.1.tar.xz
    b2751fccb6cc4c77708113cd78b561059b6fa904b24162fa0be2d60273d27b8e  v8.0/ffmpeg-8.0.tar.xz
