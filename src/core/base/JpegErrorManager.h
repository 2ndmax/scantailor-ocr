// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_JPEGERRORMANAGER_H_
#define SCANTAILOR_CORE_JPEGERRORMANAGER_H_

#include <QString>
#include <csetjmp>
#include <cstdio>

#include "ImageLoadErrors.h"
#include "NonCopyable.h"

extern "C" {
#include <jpeglib.h>
}

class JpegErrorManager : public jpeg_error_mgr {
  DECLARE_NON_COPYABLE(JpegErrorManager)

 public:
  explicit JpegErrorManager(bool captureWarnings = true) : jpeg_error_mgr() {
    jpeg_std_error(this);
    error_exit = &JpegErrorManager::errorExit;
    if (captureWarnings) {
      // libjpeg prints its warnings to stderr, which is invisible in a GUI.
      output_message = &JpegErrorManager::outputMessage;
    }
  }

  jmp_buf& jmpBuf() { return m_jmpBuf; }

 private:
  static void errorExit(j_common_ptr cinfo) {
    // Shown with the file that couldn't be loaded, as the messages of libtiff and OpenJPEG.
    ImageLoadErrorCapture::addError(formatMessage(cinfo));
    longjmp(object(cinfo)->jmpBuf(), 1);
  }

  static void outputMessage(j_common_ptr cinfo) { ImageLoadErrorCapture::addWarning(formatMessage(cinfo)); }

  static QString formatMessage(j_common_ptr cinfo) {
    char buffer[JMSG_LENGTH_MAX] = {};
    cinfo->err->format_message(cinfo, buffer);
    return QString::fromLocal8Bit(buffer);
  }

  static JpegErrorManager* object(j_common_ptr cinfo) { return static_cast<JpegErrorManager*>(cinfo->err); }

  jmp_buf m_jmpBuf{};
};

#endif  // ifndef SCANTAILOR_CORE_JPEGERRORMANAGER_H_
