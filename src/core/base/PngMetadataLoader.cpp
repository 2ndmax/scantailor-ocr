// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "PngMetadataLoader.h"

#include <png.h>

#include <QIODevice>

#include "Dpm.h"
#include "ImageMetadata.h"
#include "NonCopyable.h"

namespace {
class PngHandle {
  DECLARE_NON_COPYABLE(PngHandle)

 public:
  PngHandle();

  ~PngHandle();

  png_structp handle() const { return m_png; }

  png_infop info() const { return m_info; }

 private:
  png_structp m_png;
  png_infop m_info;
};


// REVIEW-NOTE (2026-10): no error/warning callbacks are given to libpng -> its messages go to stderr
// instead of ImageLoadErrorCapture. Not fixed because loading still fails with a generic error.
PngHandle::PngHandle()
    : m_png(png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr)), m_info(nullptr) {
  if (!m_png) {
    throw std::bad_alloc();
  }
  m_info = png_create_info_struct(m_png);
  if (!m_info) {
    // The destructor doesn't run for a constructor that throws.
    png_destroy_read_struct(&m_png, nullptr, nullptr);
    throw std::bad_alloc();
  }
}

PngHandle::~PngHandle() {
  png_destroy_read_struct(&m_png, &m_info, nullptr);
}
}  // namespace

static void readFn(png_structp pngPtr, png_bytep data, png_size_t length) {
  auto* ioDevice = (QIODevice*) png_get_io_ptr(pngPtr);
  while (length > 0) {
    const qint64 read = ioDevice->read((char*) data, length);
    if (read <= 0) {
      png_error(pngPtr, "Read Error");
      return;
    }
    // Note: a short read has to advance the destination pointer as well,
    // or the next iteration would overwrite what we've just read.
    data += read;
    length -= read;
  }
}

ImageMetadataLoader::Status PngMetadataLoader::loadMetadata(QIODevice& ioDevice,
                                                            const VirtualFunction<void, const ImageMetadata&>& out) {
  if (!ioDevice.isReadable()) {
    return GENERIC_ERROR;
  }

  png_byte signature[8];
  if (ioDevice.peek(reinterpret_cast<char*>(signature), 8) != 8) {
    return FORMAT_NOT_RECOGNIZED;
  }

  if (png_sig_cmp(signature, 0, sizeof(signature)) != 0) {
    return FORMAT_NOT_RECOGNIZED;
  }

  PngHandle png;

  // REVIEW-NOTE (2026-10): a libpng error longjmp()s back here -> destructors of objects in the
  // frames jumped over are skipped, and locals changed after setjmp() are indeterminate.
  // Not fixed because no such object exists: png is created before setjmp() and its two pointers
  // never change afterwards, readFn and libpng hold no objects with destructors, and size and dpi
  // are created only after png_read_info(), the last call that can longjmp().
  if (setjmp(png_jmpbuf(png.handle()))) {
    return GENERIC_ERROR;
  }

  png_set_read_fn(png.handle(), &ioDevice, &readFn);
  png_read_info(png.handle(), png.info());

  QSize size;
  Dpi dpi;
  // png_read_info() refuses sides over 2^31 - 1 (the PNG limit, and libpng's default limit is 1,000,000), so they
  // fit in int.
  size.setWidth(png_get_image_width(png.handle(), png.info()));
  size.setHeight(png_get_image_height(png.handle(), png.info()));
  png_uint_32 resX = 0;
  png_uint_32 resY = 0;
  int unitType = 0;
  if (png_get_pHYs(png.handle(), png.info(), &resX, &resY, &unitType)) {
    // 100000 dpi in dots/meter (matches TiffReader::getDpi()'s plausibility limit and fits in int).
    constexpr png_uint_32 maxDpm = 3937008u;
    if ((unitType == PNG_RESOLUTION_METER) && (resX > 0) && (resY > 0) && (resX < maxDpm) && (resY < maxDpm)) {
      dpi = Dpm(static_cast<int>(resX), static_cast<int>(resY));
    }
  }

  out(ImageMetadata(size, dpi));
  return LOADED;
}  // PngMetadataLoader::loadMetadata
