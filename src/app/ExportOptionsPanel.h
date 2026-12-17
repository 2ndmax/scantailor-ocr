// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_EXPORTOPTIONSPANEL_H_
#define SCANTAILOR_APP_EXPORTOPTIONSPANEL_H_

#include <QWidget>

#include "ProcessingOptions.h"

class QCheckBox;
class PdfCompressionPanel;
class OcrPanel;

class ExportOptionsPanel : public QWidget {
  Q_OBJECT
 public:
  enum class Context { Profile, Project };
  explicit ExportOptionsPanel(Context context, QWidget* parent = nullptr);

  OcrPanel* ocrPanel() const { return m_ocr; }

  void setOptions(const ProcessingOptions& options);

  /** Only updates export settings, preserving the output step's options. */
  void storeOptions(ProcessingOptions& options) const;

 signals:
  void optionsChanged();

 private:
  QWidget* createFormats();
  ProcessingOptions::Formats formats() const;
  void updateAvailability();

  OcrPanel* m_ocr;
  PdfCompressionPanel* m_compression;
  QWidget* m_ocrGroup;
  QWidget* m_compressionGroup;

  QCheckBox* m_pdf = nullptr;
  QWidget* m_pdfOptions = nullptr;
  QCheckBox* m_pdfA = nullptr;
  QCheckBox* m_textLayer = nullptr;
  QCheckBox* m_txt = nullptr;
  QCheckBox* m_hocr = nullptr;
  QCheckBox* m_alto = nullptr;
};

#endif  // SCANTAILOR_APP_EXPORTOPTIONSPANEL_H_
