// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PROCESSINGSTEP_H_
#define SCANTAILOR_CORE_PROCESSINGSTEP_H_

namespace processing {
// The indices shared by the processing chain, the GUI, previews and CLI progress.
// Export runs after the chain and has no filter of its own.
enum Step { FIX_ORIENTATION, SPLIT_PAGES, DESKEW, SELECT_CONTENT, MARGINS, OUTPUT };
}  // namespace processing

#endif
