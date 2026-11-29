// src/ops/image_rotate.hpp: 90-degree PNG / JPEG rotation used by ops::rotate_image_file
// (simple_ops.cpp). Internal to navigator_ops; tests/ops may use it.
//
// PNG: decoded with libpng's simplified API in the file's own channel layout (gray, gray+alpha,
// RGB, RGBA; 16-bit files stay 16-bit), palette images become RGB(A); pixels are rotated exactly
// (lossless) and re-encoded. JPEG: decoded with libjpeg into its output colour space (RGB, gray
// or CMYK), rotated and re-encoded at quality 95 (libjpeg has no lossless transform API; this is a
// single high-quality generation). ICC profiles (APP2) and comments (COM) are kept; EXIF (APP1)
// is dropped because its orientation and thumbnail would no longer match the rotated pixels.
//
// Thread-safety: reentrant; no shared state.
#pragma once

#include <cstdint>
#include <cstdio>
#include <stop_token>

#include <navigator/types.hpp>

namespace navigator::ops::detail {

enum class ImageFormat : std::uint8_t { Unknown = 0, Png = 1, Jpeg = 2 };

// Sniffs the first bytes of `fd` (pread at offset 0). Never moves the file offset.
[[nodiscard]] ImageFormat sniff_image_format(int fd) noexcept;

// Decodes the image read from `in`, rotates it 90 degrees and encodes it to `out`.
// Errors: InvalidArgument (not decodable / unsupported layout), OutOfMemory, IoError, Cancelled.
[[nodiscard]] Result<void> rotate_image_stream(ImageFormat format, std::FILE* in, std::FILE* out,
                                               bool clockwise, const std::stop_token& stop);

} // namespace navigator::ops::detail
