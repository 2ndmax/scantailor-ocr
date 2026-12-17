// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ExportOptionsPanel.h"

#include <QCheckBox>
#include <QGridLayout>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include "CollapsibleGroupBox.h"
#include "OcrPanel.h"
#include "PdfCompressionPanel.h"

ExportOptionsPanel::ExportOptionsPanel(Context context, QWidget* parent)
    : QWidget(parent), m_ocr(new OcrPanel), m_compression(new PdfCompressionPanel) {
  const bool profile = context == Context::Profile;
  auto group = [profile](const QString& title, const char* name, QWidget* panel) {
    QGroupBox* box = profile ? new QGroupBox(title) : new CollapsibleGroupBox(title);
    box->setObjectName(name);
    if (profile) {
      box->setAlignment(Qt::AlignCenter);
    }
    auto* layout = new QVBoxLayout(box);
    layout->addWidget(panel);
    return box;
  };

  auto* formatsGroup = group(tr("Formats"), "exportFormatsPanel", createFormats());
  m_ocrGroup = group(tr("Text Recognition (OCR)"), "pdfOcrPanel", m_ocr);
  m_compressionGroup = group(tr("PDF Compression"), "pdfCompressionPanel", m_compression);
  if (profile) {
    auto* grid = new QGridLayout(this);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(3, 1);
    grid->setRowStretch(2, 1);
    grid->addWidget(formatsGroup, 0, 1, Qt::AlignTop);
    grid->addWidget(m_ocrGroup, 1, 1, Qt::AlignTop);
    grid->addWidget(m_compressionGroup, 0, 2, 2, 1, Qt::AlignTop);
  } else {
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(formatsGroup);
    layout->addWidget(m_ocrGroup);
    layout->addWidget(m_compressionGroup);
    layout->addStretch();
  }
  connect(m_ocr, &OcrPanel::optionsChanged, this, &ExportOptionsPanel::optionsChanged);
  connect(m_compression, &PdfCompressionPanel::compressionChanged, this, &ExportOptionsPanel::optionsChanged);
}

QWidget* ExportOptionsPanel::createFormats() {
  auto* panel = new QWidget;
  auto* layout = new QVBoxLayout(panel);
  layout->setContentsMargins(0, 0, 0, 0);

  m_pdf = new QCheckBox(QStringLiteral("PDF"));
  m_pdf->setToolTip(tr("Creates a PDF file with the pages as images, in the order of the export."));
  layout->addWidget(m_pdf);

  // Indented below the PDF, as they only concern it.
  m_pdfOptions = new QWidget;
  auto* pdfLayout = new QVBoxLayout(m_pdfOptions);
  pdfLayout->setContentsMargins(15, 0, 0, 0);
  m_pdfA = new QCheckBox(QStringLiteral("PDF/A-2b"));
  m_pdfA->setToolTip(
      tr("Creates the PDF as PDF/A-2b, the ISO standard for long-term archiving. The file then also contains a "
         "color profile and metadata, so it will look the same in future PDF programs. Adobe Acrobat opens "
         "such files read-only at first; editing has to be enabled there."));
  pdfLayout->addWidget(m_pdfA);
  m_textLayer = new QCheckBox(tr("Text layer (searchable)"));
  m_textLayer->setToolTip(
      tr("Puts the recognized text invisibly over the pages, so it can be searched, selected and copied in the "
         "PDF. Text recognition takes a few seconds per page."));
  pdfLayout->addWidget(m_textLayer);
  layout->addWidget(m_pdfOptions);

  m_txt = new QCheckBox(tr("Text (TXT)"));
  m_txt->setToolTip(
      tr("Creates a text file with the recognized text of all pages, in the order of the export. A page break "
         "(form feed) separates the pages."));
  layout->addWidget(m_txt);
  m_hocr = new QCheckBox(QStringLiteral("hOCR"));
  m_hocr->setToolTip(
      tr("Creates an hOCR file (HTML) with the recognized text of all pages and the place of each word on the "
         "page, for programs that process recognized text."));
  layout->addWidget(m_hocr);
  m_alto = new QCheckBox(tr("ALTO (one file per page)"));
  m_alto->setToolTip(
      tr("Creates a folder with an ALTO file (XML) for each page, with the recognized text and the place of each "
         "word on the page. Libraries and archives use this format."));
  layout->addWidget(m_alto);

  for (QCheckBox* box : {m_pdf, m_pdfA, m_textLayer, m_txt, m_hocr, m_alto}) {
    connect(box, &QCheckBox::toggled, this, [this] {
      if (!signalsBlocked()) {
        updateAvailability();
        emit optionsChanged();
      }
    });
  }
  return panel;
}

void ExportOptionsPanel::setOptions(const ProcessingOptions& options) {
  const QSignalBlocker blocker(this);
  m_ocr->setOptions(options.ocr);
  m_compression->setOptions(options.pdf);
  m_pdf->setChecked(options.formats.pdf);
  m_pdfA->setChecked(options.pdf.pdfA);
  m_textLayer->setChecked(options.pdf.textLayer);
  m_txt->setChecked(options.formats.txt);
  m_hocr->setChecked(options.formats.hocr);
  m_alto->setChecked(options.formats.alto);
  updateAvailability();
}

void ExportOptionsPanel::storeOptions(ProcessingOptions& options) const {
  m_compression->storeOptions(options.pdf);
  m_ocr->storeOptions(options.ocr);
  options.formats = formats();
  options.pdf.pdfA = m_pdfA->isChecked();
  options.pdf.textLayer = m_textLayer->isChecked();
}

ProcessingOptions::Formats ExportOptionsPanel::formats() const {
  return {m_pdf->isChecked(), m_txt->isChecked(), m_hocr->isChecked(), m_alto->isChecked()};
}

void ExportOptionsPanel::updateAvailability() {
  const auto selected = formats();
  const bool needsText = selected.needsTextRecognition(m_textLayer->isChecked());
  m_pdfOptions->setEnabled(selected.pdf);
  m_compressionGroup->setEnabled(selected.pdf);
  m_ocrGroup->setEnabled(needsText);
  m_ocr->setTextNeeded(needsText);
}
