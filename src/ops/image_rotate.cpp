// src/ops/image_rotate.cpp: see image_rotate.hpp. libjpeg errors longjmp back into the two
// small C-style functions below only; every C++ object they touch lives in a JpegJob created
// by the caller before setjmp, so no destructor is ever skipped.
#include "image_rotate.hpp"

#include <array>
#include <csetjmp>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <vector>

#include <jpeglib.h>
#include <png.h>
#include <unistd.h>

namespace navigator::ops::detail {
namespace {

constexpr std::uint32_t kMaxDimension = 30'000;
constexpr std::uint64_t kMaxPixels = std::uint64_t{200} * 1000U * 1000U; // 200 MP

// Rotates `src` (w x h pixels of `bpp` bytes, rows packed) by 90 degrees into a packed buffer.
[[nodiscard]] std::vector<std::uint8_t> rotate_pixels(const std::vector<std::uint8_t>& src,
                                                      std::size_t w, std::size_t h, std::size_t bpp,
                                                      bool clockwise) {
    std::vector<std::uint8_t> dst(src.size());
    const std::size_t dst_w = h;          // rotated width
    for (std::size_t r = 0; r < w; ++r) { // destination rows = source columns
        for (std::size_t c = 0; c < dst_w; ++c) {
            const std::size_t sx = clockwise ? r : w - 1 - r;
            const std::size_t sy = clockwise ? h - 1 - c : c;
            std::memcpy(&dst[(r * dst_w + c) * bpp], &src[(sy * w + sx) * bpp], bpp);
        }
    }
    return dst;
}

[[nodiscard]] bool dimensions_ok(std::uint64_t w, std::uint64_t h) {
    return w > 0 && h > 0 && w <= kMaxDimension && h <= kMaxDimension && w * h <= kMaxPixels;
}

// ---- PNG ------------------------------------------------------------------------------------

[[nodiscard]] Result<void> rotate_png(std::FILE* in, std::FILE* out, bool clockwise,
                                      const std::stop_token& stop) {
    png_image image{};
    image.version = PNG_IMAGE_VERSION;
    if (png_image_begin_read_from_stdio(&image, in) == 0) {
        return fail(ErrorCode::InvalidArgument, std::string("rotate: not a PNG: ") + image.message);
    }
    image.format &= ~static_cast<png_uint_32>(PNG_FORMAT_FLAG_COLORMAP);
    if (!dimensions_ok(image.width, image.height)) {
        png_image_free(&image);
        return fail(ErrorCode::InvalidArgument, "rotate: image too large");
    }
    const auto stride = PNG_IMAGE_ROW_STRIDE(image);
    std::vector<std::uint8_t> pixels(PNG_IMAGE_BUFFER_SIZE(image, stride));
    if (png_image_finish_read(&image, nullptr, pixels.data(), static_cast<png_int_32>(stride),
                              nullptr) == 0) {
        return fail(ErrorCode::InvalidArgument,
                    std::string("rotate: PNG decode failed: ") + image.message);
    }
    if (stop.stop_requested()) {
        return fail(ErrorCode::Cancelled, "rotate: cancelled");
    }
    const std::size_t bpp = PNG_IMAGE_PIXEL_SIZE(image.format);
    std::vector<std::uint8_t> rotated =
        rotate_pixels(pixels, image.width, image.height, bpp, clockwise);
    png_image outimg{};
    outimg.version = PNG_IMAGE_VERSION;
    outimg.width = image.height;
    outimg.height = image.width;
    outimg.format = image.format;
    if (png_image_write_to_stdio(&outimg, out, 0, rotated.data(), 0, nullptr) == 0) {
        return fail(ErrorCode::IoError,
                    std::string("rotate: PNG encode failed: ") + outimg.message);
    }
    return ok();
}

// ---- JPEG -----------------------------------------------------------------------------------

struct Marker {
    int code = 0;
    std::vector<std::uint8_t> data;
};

struct JpegErr {
    jpeg_error_mgr pub{};
    std::jmp_buf jump{};
    std::array<char, JMSG_LENGTH_MAX> message{};
};

struct JpegJob {
    JpegErr err;
    jpeg_decompress_struct d{};
    jpeg_compress_struct c{};
    bool d_created = false;
    bool c_created = false;
    std::vector<std::uint8_t> pixels;
    std::vector<std::uint8_t> rotated;
    std::vector<Marker> markers;
    JDIMENSION width = 0;
    JDIMENSION height = 0;
    int components = 0;
    J_COLOR_SPACE color_space = JCS_UNKNOWN;
    bool too_large = false;
    bool oom = false;

    JpegJob() = default;
    JpegJob(const JpegJob&) = delete;
    JpegJob& operator=(const JpegJob&) = delete;
    JpegJob(JpegJob&&) = delete;
    JpegJob& operator=(JpegJob&&) = delete;
    ~JpegJob() {
        if (d_created) {
            jpeg_destroy_decompress(&d);
        }
        if (c_created) {
            jpeg_destroy_compress(&c);
        }
    }
};

[[noreturn]] void jpeg_on_error(j_common_ptr cinfo) {
    auto* err = reinterpret_cast<JpegErr*>(cinfo->err); // NOLINT: libjpeg's documented pattern
    (*cinfo->err->format_message)(cinfo, err->message.data());
    std::longjmp(err->jump, 1);
}

void jpeg_silence(j_common_ptr /*cinfo*/) {}

// Returns false when libjpeg reported an error (message in job.err.message).
bool jpeg_decode(JpegJob& job, std::FILE* in) {
    job.d.err = jpeg_std_error(&job.err.pub);
    job.err.pub.error_exit = jpeg_on_error;
    job.err.pub.output_message = jpeg_silence;
    if (setjmp(job.err.jump) != 0) { // NOLINT(cert-err52-cpp): libjpeg error recovery
        return false;
    }
    jpeg_create_decompress(&job.d);
    job.d_created = true;
    jpeg_stdio_src(&job.d, in);
    jpeg_save_markers(&job.d, JPEG_APP0 + 2, 0xFFFF); // ICC profile
    jpeg_save_markers(&job.d, JPEG_COM, 0xFFFF);
    (void)jpeg_read_header(&job.d, TRUE);
    if (!dimensions_ok(job.d.image_width, job.d.image_height)) {
        job.too_large = true;
        return false;
    }
    (void)jpeg_start_decompress(&job.d);
    job.width = job.d.output_width;
    job.height = job.d.output_height;
    job.components = job.d.output_components;
    job.color_space = job.d.out_color_space;
    const std::size_t row =
        static_cast<std::size_t>(job.width) * static_cast<std::size_t>(job.components);
    try {
        job.pixels.resize(row * job.height);
    } catch (const std::bad_alloc&) {
        job.oom = true;
        return false;
    }
    while (job.d.output_scanline < job.d.output_height) {
        JSAMPROW rowp = &job.pixels[row * job.d.output_scanline];
        (void)jpeg_read_scanlines(&job.d, &rowp, 1);
    }
    for (jpeg_saved_marker_ptr m = job.d.marker_list; m != nullptr; m = m->next) {
        try {
            job.markers.push_back(Marker{m->marker, {m->data, m->data + m->data_length}});
        } catch (const std::bad_alloc&) {
            job.oom = true;
            return false;
        }
    }
    (void)jpeg_finish_decompress(&job.d);
    return true;
}

bool jpeg_encode(JpegJob& job, std::FILE* out) {
    job.c.err = jpeg_std_error(&job.err.pub);
    job.err.pub.error_exit = jpeg_on_error;
    job.err.pub.output_message = jpeg_silence;
    if (setjmp(job.err.jump) != 0) { // NOLINT(cert-err52-cpp): libjpeg error recovery
        return false;
    }
    jpeg_create_compress(&job.c);
    job.c_created = true;
    jpeg_stdio_dest(&job.c, out);
    job.c.image_width = job.height; // rotated
    job.c.image_height = job.width;
    job.c.input_components = job.components;
    job.c.in_color_space = job.color_space;
    jpeg_set_defaults(&job.c);
    jpeg_set_quality(&job.c, 95, TRUE);
    job.c.optimize_coding = TRUE;
    jpeg_start_compress(&job.c, TRUE);
    for (const Marker& m : job.markers) {
        jpeg_write_marker(&job.c, m.code, m.data.data(), static_cast<unsigned>(m.data.size()));
    }
    const std::size_t row =
        static_cast<std::size_t>(job.height) * static_cast<std::size_t>(job.components);
    while (job.c.next_scanline < job.c.image_height) {
        JSAMPROW rowp = &job.rotated[row * job.c.next_scanline];
        (void)jpeg_write_scanlines(&job.c, &rowp, 1);
    }
    jpeg_finish_compress(&job.c);
    return true;
}

[[nodiscard]] Result<void> rotate_jpeg(std::FILE* in, std::FILE* out, bool clockwise,
                                       const std::stop_token& stop) {
    auto job = std::make_unique<JpegJob>();
    if (!jpeg_decode(*job, in)) {
        if (job->too_large) {
            return fail(ErrorCode::InvalidArgument, "rotate: image too large");
        }
        if (job->oom) {
            return fail(ErrorCode::OutOfMemory, "rotate: out of memory");
        }
        return fail(ErrorCode::InvalidArgument,
                    std::string("rotate: JPEG decode failed: ") + job->err.message.data());
    }
    if (stop.stop_requested()) {
        return fail(ErrorCode::Cancelled, "rotate: cancelled");
    }
    job->rotated = rotate_pixels(job->pixels, job->width, job->height,
                                 static_cast<std::size_t>(job->components), clockwise);
    job->pixels.clear();
    job->pixels.shrink_to_fit();
    if (!jpeg_encode(*job, out)) {
        return fail(ErrorCode::IoError,
                    std::string("rotate: JPEG encode failed: ") + job->err.message.data());
    }
    return ok();
}

} // namespace

ImageFormat sniff_image_format(int fd) noexcept {
    std::array<unsigned char, 8> head{};
    const ssize_t n = ::pread(fd, head.data(), head.size(), 0);
    if (n >= 8 && std::memcmp(head.data(), "\x89PNG\r\n\x1a\n", 8) == 0) {
        return ImageFormat::Png;
    }
    if (n >= 3 && head[0] == 0xFF && head[1] == 0xD8 && head[2] == 0xFF) {
        return ImageFormat::Jpeg;
    }
    return ImageFormat::Unknown;
}

Result<void> rotate_image_stream(ImageFormat format, std::FILE* in, std::FILE* out, bool clockwise,
                                 const std::stop_token& stop) {
    try {
        switch (format) {
        case ImageFormat::Png: return rotate_png(in, out, clockwise, stop);
        case ImageFormat::Jpeg: return rotate_jpeg(in, out, clockwise, stop);
        case ImageFormat::Unknown: break;
        }
        return fail(ErrorCode::Unsupported, "rotate: only PNG and JPEG images can be rotated");
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::OutOfMemory, "rotate: out of memory");
    }
}

} // namespace navigator::ops::detail
