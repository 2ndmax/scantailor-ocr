// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ExportView.h"

#include <QApplication>
#include <QCursor>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QHash>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPixmap>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QTimer>
#include <QToolTip>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <utility>

#include "AccentFrameButton.h"
#include "CollapsibleGroupBox.h"
#include "ElidedPathLabel.h"
#include "ExportFormatsPanel.h"
#include "ExportJob.h"
#include "ExportPageTileDelegate.h"
#include "ExportRunController.h"
#include "ImageId.h"
#include "OcrPanel.h"
#include "PdfCompressionPanel.h"
#include "PdfPageOrder.h"
#include "SectionHeading.h"
#include "ThumbnailLoadResult.h"

class ExportView::ThumbnailHandler : public ThumbnailPixmapCache::CompletionHandler {
 public:
  ThumbnailHandler(ExportView* view, const int generation, const int entryIndex)
      : m_view(view), m_generation(generation), m_entryIndex(entryIndex) {}

  void operator()(const ThumbnailLoadResult& result) override {
    m_view->thumbnailLoaded(m_generation, m_entryIndex, result);
  }

 private:
  ExportView* m_view;
  int m_generation;
  int m_entryIndex;
};


ExportView::ExportView(std::shared_ptr<ThumbnailPixmapCache> thumbnailCache,
                       std::shared_ptr<ProcessingOptions> processingOptions,
                       QWidget* parent)
    : QWidget(parent), m_thumbnailCache(std::move(thumbnailCache)), m_processingOptions(std::move(processingOptions)) {
  setAutoFillBackground(true);
  auto* mainLayout = new QVBoxLayout(this);
  mainLayout->setContentsMargins(0, 0, 0, 0);
  mainLayout->setSpacing(0);

  // Page list in the main area, full width over the imageView canvas background, with a footer strip below.
  // Tiles from left to right, then on the next row, like reading. The list mode (rather than
  // the icon mode) keeps drag and drop a change of the order.
  m_pageList = new QListWidget;
  m_pageList->setObjectName(QStringLiteral("exportPageList"));
  m_pageList->setFrameShape(QFrame::NoFrame);
  m_pageList->setViewMode(QListView::ListMode);
  m_pageList->setFlow(QListView::LeftToRight);
  m_pageList->setWrapping(true);
  m_pageList->setResizeMode(QListView::Adjust);
  m_pageList->setUniformItemSizes(true);
  m_pageList->setSpacing(4);
  m_pageList->setIconSize(ExportPageTileDelegate::THUMBNAIL_SIZE);
  m_pageList->setItemDelegate(new ExportPageTileDelegate(
      [this](const int entryIndex) {
        if ((entryIndex < 0) || (entryIndex >= static_cast<int>(m_entries.size()))) {
          return QString();
        }
        return ExportPageTileDelegate::formatPageToolTip(m_entries[entryIndex].page, currentPdfOptions());
      },
      m_pageList));
  m_pageList->setSelectionMode(QAbstractItemView::ExtendedSelection);
  m_pageList->setDragDropMode(QAbstractItemView::InternalMove);
  m_pageList->setDefaultDropAction(Qt::MoveAction);
  mainLayout->addWidget(m_pageList, 1);

  auto* footer = new QFrame;
  footer->setObjectName(QStringLiteral("exportFooter"));
  footer->setAutoFillBackground(true);
  auto* footerLayout = new QVBoxLayout(footer);
  footerLayout->setContentsMargins(8, 6, 8, 8);
  footerLayout->setSpacing(4);

  m_selectionLabel = new QLabel;
  footerLayout->addWidget(m_selectionLabel);

  auto* listButtons = new QHBoxLayout;
  m_allButton = new QPushButton(tr("All"));
  m_noneButton = new QPushButton(tr("None"));
  m_forwardButton = new QPushButton(tr("Move forward"));
  m_backButton = new QPushButton(tr("Move back"));
  m_allButton->setToolTip(tr("Include all output pages in the export."));
  m_noneButton->setToolTip(tr("Exclude all pages from the export."));
  m_forwardButton->setToolTip(
      tr("Move the selected pages one place towards the start of the export. Pages can also be moved with drag "
         "and drop."));
  m_backButton->setToolTip(
      tr("Move the selected pages one place towards the end of the export. Pages can also be moved with drag and "
         "drop."));
  listButtons->addWidget(m_allButton);
  listButtons->addWidget(m_noneButton);
  listButtons->addStretch(1);
  listButtons->addWidget(m_forwardButton);
  listButtons->addWidget(m_backButton);
  footerLayout->addLayout(listButtons);
  mainLayout->addWidget(footer);

  m_optionsWidget.reset(createOptionsWidget());
  m_rightPanelWidget.reset(createRightPanelWidget());

  ExportRunController::Host runHost;
  runHost.parentWidget = this;
  runHost.processingOptions = m_processingOptions;
  runHost.ocrPanel = m_ocrPanel;
  runHost.progressBar = m_progressBar;
  runHost.cancelButton = m_cancelButton;
  runHost.folderPath = [this]() { return m_folderLabel->path(); };
  runHost.exportName = [this]() { return m_nameEdit->text(); };
  runHost.collectSelectedPages = [this](int* outdatedCount) { return collectSelectedExportPages(outdatedCount); };
  runHost.showStatus = [this](const QString& text, const Qt::TextFormat format) { showStatus(text, format); };
  runHost.showPreview = [this]() { showPreview(); };
  runHost.setRunning = [this](const bool running) { setRunning(running); };
  m_runController = std::make_unique<ExportRunController>(std::move(runHost), this);

  connect(m_statusLabel, &QLabel::linkActivated, this,
          [](const QString& link) { QDesktopServices::openUrl(QUrl(link)); });
  connect(m_statusLabel, &QLabel::linkHovered, this, [](const QString& link) {
    QToolTip::showText(QCursor::pos(), link.isEmpty() ? QString() : QDir::toNativeSeparators(QUrl(link).toLocalFile()));
  });

  connect(m_pageList, &QListWidget::itemChanged, this, &ExportView::updatePositions);
  connect(m_pageList, &QListWidget::itemChanged, this, &ExportView::updateControls);
  connect(m_pageList, &QListWidget::itemSelectionChanged, this, &ExportView::updateControls);
  // Drag and drop as well as the buttons move items.
  connect(m_pageList->model(), &QAbstractItemModel::rowsMoved, this, &ExportView::updatePositions);
  // A new order makes the result of the last export outdated (see showStatus()).
  connect(m_pageList->model(), &QAbstractItemModel::rowsMoved, this, &ExportView::updateControls);
  connect(m_pageList->model(), &QAbstractItemModel::rowsInserted, this, &ExportView::updatePositions);
  connect(m_pageList->model(), &QAbstractItemModel::rowsRemoved, this, &ExportView::updatePositions);
  connect(m_pageList->model(), &QAbstractItemModel::rowsRemoved, this,
          [this]() { QTimer::singleShot(0, this, &ExportView::updateControls); });
  connect(m_allButton, &QPushButton::clicked, this, [this]() { setAllChecked(Qt::Checked); });
  connect(m_noneButton, &QPushButton::clicked, this, [this]() { setAllChecked(Qt::Unchecked); });
  connect(m_outputMissingButton, &QPushButton::clicked, this, &ExportView::outputMissingPagesRequested);
  connect(m_forwardButton, &QPushButton::clicked, this, &ExportView::moveForward);
  connect(m_backButton, &QPushButton::clicked, this, &ExportView::moveBack);
  connect(m_nameEdit, &QLineEdit::textEdited, this, [this]() {
    m_fileChosen = true;
    showPreview();
  });
  connect(m_browseButton, &QPushButton::clicked, this, &ExportView::browse);
  connect(m_createButton, &QPushButton::clicked, this, &ExportView::startExport);
  connect(m_cancelButton, &QPushButton::clicked, this, [this]() { m_runController->cancelExport(); });

  updateFormatDependents();
}

ExportView::~ExportView() {
  // Stop the export thread before child widgets (progress bar, buttons, panels) are destroyed.
  m_runController.reset();
}

QWidget* ExportView::createOptionsWidget() {
  auto* widget = new QWidget;
  // The default margins, as around the options of the other steps.
  auto* layout = new QVBoxLayout(widget);

  // Collapsible like the panels of the other steps; the object name keeps its collapsed state.
  // First what is created, then how the text is recognized, then the panels of the PDF alone.
  auto* formatsGroup = new CollapsibleGroupBox(tr("Formats"));
  formatsGroup->setObjectName("exportFormatsPanel");
  auto* formatsLayout = new QVBoxLayout(formatsGroup);
  m_formatsPanel = new ExportFormatsPanel;
  m_formatsPanel->setOptions(*m_processingOptions);
  formatsLayout->addWidget(m_formatsPanel);
  layout->addWidget(formatsGroup);
  connect(m_formatsPanel, &ExportFormatsPanel::optionsChanged, this, &ExportView::saveSettings);

  auto* ocrGroup = new CollapsibleGroupBox(tr("Text Recognition (OCR)"));
  ocrGroup->setObjectName("pdfOcrPanel");
  auto* ocrGroupLayout = new QVBoxLayout(ocrGroup);
  m_ocrPanel = new OcrPanel;
  m_ocrPanel->setOptions(m_processingOptions->ocr);
  ocrGroupLayout->addWidget(m_ocrPanel);
  layout->addWidget(ocrGroup);
  m_ocrGroup = ocrGroup;
  connect(m_ocrPanel, &OcrPanel::optionsChanged, this, &ExportView::saveSettings);

  auto* compressionGroup = new CollapsibleGroupBox(tr("PDF Compression"));
  compressionGroup->setObjectName("pdfCompressionPanel");
  auto* compressionLayout = new QVBoxLayout(compressionGroup);
  m_compressionPanel = new PdfCompressionPanel;
  m_compressionPanel->setOptions(m_processingOptions->pdf);
  compressionLayout->addWidget(m_compressionPanel);
  layout->addWidget(compressionGroup);
  m_compressionGroup = compressionGroup;
  connect(m_compressionPanel, &PdfCompressionPanel::compressionChanged, this, &ExportView::compressionChanged);

  layout->addStretch(1);
  return widget;
}  // ExportView::createOptionsWidget

QWidget* ExportView::createRightPanelWidget() {
  auto* rightPane = new QWidget;
  auto* rightLayout = new QVBoxLayout(rightPane);

  auto* exportGroup = new CollapsibleGroupBox(tr("Export Files"));
  exportGroup->setObjectName("exportFilesPanel");
  auto* exportLayout = new QVBoxLayout(exportGroup);

  auto* folderHeader = new QHBoxLayout;
  folderHeader->addWidget(new QLabel(tr("Folder:")), 1);
  m_browseButton = new QPushButton(tr("Change..."));
  m_browseButton->setToolTip(tr("Choose the folder for the exported files."));
  m_browseButton->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  folderHeader->addWidget(m_browseButton);
  exportLayout->addLayout(folderHeader);

  m_folderLabel = new ElidedPathLabel;
  m_folderLabel->setContentsMargins(0, 0, 0, 4);
  exportLayout->addWidget(m_folderLabel);

  exportLayout->addWidget(new QLabel(tr("File name:")));
  m_nameEdit = new QLineEdit;
  m_nameEdit->setToolTip(tr("The name of the exported files, without extension. Each format adds its own."));
  exportLayout->addWidget(m_nameEdit);

  exportLayout->addSpacing(6);
  m_statusLabel = new QLabel;
  m_statusLabel->setWordWrap(true);
  m_statusLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
  // After an export it holds links to the files, which the keyboard reaches as well.
  m_statusLabel->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse
                                         | Qt::LinksAccessibleByKeyboard);
  exportLayout->addWidget(m_statusLabel);

  m_progressBar = new QProgressBar;
  m_progressBar->setRange(0, 1);
  m_progressBar->setValue(0);
  m_progressBar->setFormat("%v / %m");
  m_progressBar->setVisible(false);
  exportLayout->addWidget(m_progressBar);

  exportLayout->addSpacing(4);
  m_cancelButton = new QPushButton(tr("Cancel"));
  m_cancelButton->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  m_cancelButton->setVisible(false);
  m_createButton = new AccentFrameButton(tr("Export"));
  m_createButton->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  m_createButton->setDefault(true);
  exportLayout->addWidget(m_cancelButton, 0, Qt::AlignHCenter);
  exportLayout->addWidget(m_createButton, 0, Qt::AlignHCenter);

  rightLayout->addWidget(createOutputPagesGroup());
  rightLayout->addWidget(exportGroup);
  rightLayout->addWidget(createQualityGroup());
  rightLayout->addStretch(1);
  return rightPane;
}  // ExportView::createRightPanelWidget

QWidget* ExportView::createOutputPagesGroup() {
  auto* outputGroup = new CollapsibleGroupBox(tr("Source Files"));
  outputGroup->setObjectName("exportOutputPagesPanel");
  auto* layout = new QVBoxLayout(outputGroup);

  m_outputUpToDateLabel = new QLabel;
  m_outputUpToDateLabel->setWordWrap(true);
  layout->addWidget(m_outputUpToDateLabel);

  m_missingLabel = new QLabel;
  m_missingLabel->setWordWrap(true);
  layout->addWidget(m_missingLabel);

  m_outdatedLabel = new QLabel;
  m_outdatedLabel->setWordWrap(true);
  layout->addWidget(m_outdatedLabel);

  m_outputMissingButton = new QPushButton(tr("Output missing and changed pages"));
  m_outputMissingButton->setToolTip(
      tr("Process the pages not output yet or changed since the output in the Output step, then come back here."));
  m_outputMissingButton->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  layout->addSpacing(4);
  layout->addWidget(m_outputMissingButton, 0, Qt::AlignHCenter);

  return outputGroup;
}  // ExportView::createOutputPagesGroup

QWidget* ExportView::createQualityGroup() {
  // Quality: the compression of the ticked pages, in the output folder and in the PDF.
  auto* qualityGroup = new CollapsibleGroupBox(tr("Quality"));
  qualityGroup->setObjectName("pdfQualityPanel");
  m_qualityLayout = new QFormLayout(qualityGroup);
  m_qualityLayout->setRowWrapPolicy(QFormLayout::DontWrapRows);
  // Labels stay at the top of values that wrap.
  m_qualityLayout->setLabelAlignment(Qt::AlignLeft | Qt::AlignTop);
  const QString kindLabels[3] = {tr("Color / grayscale:"), tr("Posterized:"), tr("Black and white:")};
  auto addPart = [this, &kindLabels](const QString& heading, const QString& toolTip, const bool first, QLabel** rows,
                                     QLabel** noPages, QLabel** warning) {
    auto* sectionHeading = new SectionHeading(heading);
    sectionHeading->setToolTip(toolTip);
    sectionHeading->setFirst(first);
    m_qualityLayout->addRow(sectionHeading);
    *noPages = new QLabel(tr("No pages selected."));
    m_qualityLayout->addRow(*noPages);
    for (int i = 0; i < 3; ++i) {
      rows[i] = new QLabel;
      rows[i]->setWordWrap(true);
      auto* label = new QLabel(kindLabels[i]);
      label->setToolTip(toolTip);
      rows[i]->setToolTip(toolTip);
      m_qualityLayout->addRow(label, rows[i]);
    }
    *warning = new QLabel;
    (*warning)->setWordWrap(true);
    m_qualityLayout->addRow(*warning);
  };
  addPart(tr("Source Files (TIFF)"),
          tr("The compression of the TIFF files in the output folder that the selected pages are made from, as set "
             "in the TIFF Compression panel of the Output step when the pages were processed. The numbers count the "
             "pages; pages with split output count with their picture and with their text."),
          true, m_tiffQuality, &m_tiffNoPages, &m_tiffWarning);
  addPart(QStringLiteral("PDF"),
          tr("How the selected pages are compressed in the PDF, as set in the PDF Compression panel. The numbers "
             "count the pages; pages with split output count with their picture and with their text."),
          false, m_pdfQuality, &m_pdfNoPages, &m_pdfWarning);
  m_qualityGroup = qualityGroup;
  return qualityGroup;
}  // ExportView::createQualityGroup

QWidget* ExportView::optionsWidget() const {
  return m_optionsWidget.get();
}

QWidget* ExportView::rightPanelWidget() const {
  return m_rightPanelWidget.get();
}

void ExportView::setPages(std::vector<Entry> entries) {
  if (m_runController->isRunning()) {
    return;
  }

  // Thumbnails still being loaded belong to the previous pages.
  ++m_generation;
  m_entries = std::move(entries);
  m_thumbnailHandlers.clear();
  m_thumbnailHandlers.resize(m_entries.size());
  m_thumbnailShown.assign(m_entries.size(), false);

  // The order and the ticks shown so far, and the thumbnails, which are shown again until
  // they have been reloaded. The output file identifies a page.
  std::vector<PdfPageOrder::Item> previous;
  QHash<QString, QIcon> previousIcons;
  for (int row = 0; row < m_pageList->count(); ++row) {
    const QListWidgetItem* item = m_pageList->item(row);
    const QString key = item->data(ExportPageTileDelegate::KEY_ROLE).toString();
    previous.push_back(PdfPageOrder::Item{key, item->checkState() == Qt::Checked});
    if (item->flags().testFlag(Qt::ItemIsUserCheckable)) {
      previousIcons.insert(key, item->icon());
    }
  }
  std::vector<QString> projectOrder;
  QHash<QString, int> entryIndexes;
  for (int i = 0; i < static_cast<int>(m_entries.size()); ++i) {
    const QString key = QDir::cleanPath(m_entries[i].page.mainFile());
    projectOrder.push_back(key);
    entryIndexes.insert(key, i);
  }
  const std::vector<PdfPageOrder::Item> order = PdfPageOrder::merge(previous, projectOrder);

  const int scrollPos = m_pageList->verticalScrollBar()->value();
  m_filling = true;
  {
    const QSignalBlocker blocker(m_pageList);
    m_pageList->clear();
    for (const PdfPageOrder::Item& orderItem : order) {
      const int i = entryIndexes.value(orderItem.key);
      const ExportPage& page = m_entries[i].page;
      auto* item = new QListWidgetItem(m_pageList);
      item->setData(ExportPageTileDelegate::ENTRY_INDEX_ROLE, i);
      item->setData(ExportPageTileDelegate::KEY_ROLE, orderItem.key);
      item->setText(m_entries[i].label);
      // Kept for pages that aren't output yet, for when they are.
      item->setCheckState(orderItem.checked ? Qt::Checked : Qt::Unchecked);
      if (page.kind() == ExportPage::MISSING) {
        // Can't be ticked or selected; the placeholder shows the hourglass of pages not processed yet.
        item->setFlags(Qt::ItemIsEnabled);
        item->setIcon(ExportPageTileDelegate::makeThumbnailIcon(m_pageList, QPixmap(), m_placeholderAspect, true));
      } else {
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable | Qt::ItemIsDragEnabled);
        item->setIcon(previousIcons.value(
            orderItem.key, ExportPageTileDelegate::makeThumbnailIcon(m_pageList, QPixmap(), m_placeholderAspect, false,
                                                                     page.isOutdated())));
      }
    }
  }
  m_filling = false;
  updatePageSigns();
  updatePositions();
  QTimer::singleShot(0, this, [this, scrollPos]() { m_pageList->verticalScrollBar()->setValue(scrollPos); });

  for (int i = 0; i < static_cast<int>(m_entries.size()); ++i) {
    if (m_entries[i].page.kind() != ExportPage::MISSING) {
      requestThumbnail(m_generation, i);
    }
  }
  updateControls();
}  // ExportView::setPages

void ExportView::setDefaultBase(const QString& base) {
  if (!m_fileChosen) {
    const QFileInfo info(base);
    m_folderLabel->setPath(info.path());
    m_nameEdit->setText(info.fileName());
    updateControls();
  }
}

void ExportView::setProjectContext(const QString& projectFile, std::shared_ptr<ProjectPages> pages) {
  m_runController->setProjectContext(projectFile, std::move(pages));
}

bool ExportView::isRunning() const {
  return m_runController->isRunning();
}

std::set<PageId> ExportView::pagesToOutput() const {
  std::vector<ExportPage> pages;
  pages.reserve(m_entries.size());
  for (const Entry& entry : m_entries) {
    pages.push_back(entry.page);
  }
  return ExportPage::pagesToOutput(pages);
}

void ExportView::cancelAndWait() {
  m_runController->cancelAndWait();
}

void ExportView::setAllChecked(const Qt::CheckState state) {
  {
    // Numbered once at the end rather than for every page.
    const QSignalBlocker blocker(m_pageList);
    for (int row = 0; row < m_pageList->count(); ++row) {
      QListWidgetItem* item = m_pageList->item(row);
      if (item->flags().testFlag(Qt::ItemIsUserCheckable)) {
        item->setCheckState(state);
      }
    }
  }
  updatePositions();
  updateControls();
}

void ExportView::updatePositions() {
  if (m_filling) {
    return;
  }
  // Setting the positions isn't a change by the user.
  const QSignalBlocker blocker(m_pageList);
  int position = 0;
  for (int row = 0; row < m_pageList->count(); ++row) {
    QListWidgetItem* item = m_pageList->item(row);
    const bool included = item->flags().testFlag(Qt::ItemIsUserCheckable) && (item->checkState() == Qt::Checked);
    const int newPosition = included ? ++position : 0;
    if (item->data(ExportPageTileDelegate::POSITION_ROLE).toInt() != newPosition) {
      item->setData(ExportPageTileDelegate::POSITION_ROLE, newPosition);
    }
  }
}

void ExportView::moveForward() {
  std::vector<int> rows;
  for (QListWidgetItem* item : m_pageList->selectedItems()) {
    rows.push_back(m_pageList->row(item));
  }
  std::sort(rows.begin(), rows.end());
  if (rows.empty() || (rows.front() == 0)) {
    return;
  }
  for (const int row : rows) {
    QListWidgetItem* item = m_pageList->takeItem(row);
    m_pageList->insertItem(row - 1, item);
  }
  m_pageList->clearSelection();
  for (const int row : rows) {
    m_pageList->item(row - 1)->setSelected(true);
  }
  m_pageList->scrollToItem(m_pageList->item(rows.front() - 1));
}

void ExportView::moveBack() {
  std::vector<int> rows;
  for (QListWidgetItem* item : m_pageList->selectedItems()) {
    rows.push_back(m_pageList->row(item));
  }
  std::sort(rows.begin(), rows.end(), std::greater<>());
  if (rows.empty() || (rows.front() == m_pageList->count() - 1)) {
    return;
  }
  for (const int row : rows) {
    QListWidgetItem* item = m_pageList->takeItem(row);
    m_pageList->insertItem(row + 1, item);
  }
  m_pageList->clearSelection();
  for (const int row : rows) {
    m_pageList->item(row + 1)->setSelected(true);
  }
  m_pageList->scrollToItem(m_pageList->item(rows.front() + 1));
}

void ExportView::browse() {
  const QString folder = QFileDialog::getExistingDirectory(this, tr("Choose Export Folder"), m_folderLabel->path());
  if (folder.isEmpty()) {
    return;
  }
  m_folderLabel->setPath(folder);
  m_fileChosen = true;
  showPreview();
}

std::vector<ExportPage> ExportView::collectSelectedExportPages(int* outdatedCount) const {
  std::vector<ExportPage> pages;
  int outdated = 0;
  for (int row = 0; row < m_pageList->count(); ++row) {
    const QListWidgetItem* item = m_pageList->item(row);
    if (item->flags().testFlag(Qt::ItemIsUserCheckable) && (item->checkState() == Qt::Checked)) {
      const ExportPage& page = m_entries[item->data(ExportPageTileDelegate::ENTRY_INDEX_ROLE).toInt()].page;
      pages.push_back(page);
      if (page.isOutdated()) {
        ++outdated;
      }
    }
  }
  *outdatedCount = outdated;
  return pages;
}

void ExportView::startExport() {
  m_runController->startExport();
}

void ExportView::showStatus(const QString& text, const Qt::TextFormat format) {
  m_showingStatus = true;
  // The result stands until what it is about changes.
  m_statusPages = checkedEntries();
  m_statusLabel->setTextFormat(format);
  m_statusLabel->setText(text);
}

void ExportView::showPreview() {
  m_showingStatus = false;
  updateControls();
}

void ExportView::showPreviewText(const QString& text, const Qt::TextFormat format) {
  m_statusLabel->setTextFormat(format);
  m_statusLabel->setText(text);
}

std::vector<int> ExportView::checkedEntries() const {
  std::vector<int> entries;
  for (int row = 0; row < m_pageList->count(); ++row) {
    const QListWidgetItem* item = m_pageList->item(row);
    if (item->flags().testFlag(Qt::ItemIsUserCheckable) && (item->checkState() == Qt::Checked)) {
      entries.push_back(item->data(ExportPageTileDelegate::ENTRY_INDEX_ROLE).toInt());
    }
  }
  return entries;
}

int ExportView::updateSelectionControls(const bool running) {
  int available = 0;
  for (int row = 0; row < m_pageList->count(); ++row) {
    if (m_pageList->item(row)->flags().testFlag(Qt::ItemIsUserCheckable)) {
      ++available;
    }
  }
  const int checked = checkedCount();
  m_selectionLabel->setText(tr("%1 of %2 output pages selected.").arg(checked).arg(available));

  const int total = m_pageList->count();
  const int missing = total - available;
  const int outdated = static_cast<int>(
      std::count_if(m_entries.begin(), m_entries.end(), [](const Entry& entry) { return entry.page.isOutdated(); }));
  const bool needsOutput = (missing > 0) || (outdated > 0);

  m_outputUpToDateLabel->setVisible(!needsOutput);
  if (!needsOutput) {
    m_outputUpToDateLabel->setText((total == 0) ? tr("No pages in the project.")
                                                : tr("All %n page(s) are up to date.", nullptr, total));
  }
  m_missingLabel->setVisible(missing > 0);
  if (missing > 0) {
    m_missingLabel->setText(tr("%n page(s) not output yet.", nullptr, missing));
  }
  m_outdatedLabel->setVisible(outdated > 0);
  if (outdated > 0) {
    m_outdatedLabel->setText(tr("%n page(s) changed since the output.", nullptr, outdated));
  }

  m_outputMissingButton->setVisible(needsOutput);
  m_outputMissingButton->setEnabled(!running);

  const bool hasSelection = !m_pageList->selectedItems().isEmpty();
  m_forwardButton->setEnabled(!running && hasSelection);
  m_backButton->setEnabled(!running && hasSelection);
  return checked;
}

void ExportView::updateTargetPreview(const ProcessingOptions::Formats& formats,
                                     const QString& base,
                                     const QString& targetProblem) {
  if (m_showingStatus) {
    // Left as it is.
    return;
  }
  if (!formats.any()) {
    showPreviewText(QString());
    return;
  }
  if (base.isEmpty()) {
    showPreviewText(ExportPageTileDelegate::warningSign() + ' ' + targetProblem);
    return;
  }
  const ExportPaths paths = ExportPaths::fromBase(base);
  QStringList names;
  for (const QString& file : paths.selectedFiles(formats)) {
    names.push_back(QFileInfo(file).fileName().toHtmlEscaped());
  }
  if (formats.alto) {
    names.push_back((QFileInfo(paths.altoDir).fileName() + QDir::separator()).toHtmlEscaped());
  }
  // The folder stands in the field beside it; the result names it, as the field may change.
  showPreviewText(ExportRunController::bulletList(tr("Will be created:"), names), Qt::RichText);
}

void ExportView::updateControls() {
  const bool running = m_runController->isThreadRunning();
  const int checked = updateSelectionControls(running);

  // A message or the result of the last export stands until the ticked pages or their order change;
  // the fields and the options switch back themselves (showPreview()).
  if (m_showingStatus && !running && (checkedEntries() != m_statusPages)) {
    m_showingStatus = false;
  }

  // What the export creates, or what is wrong with the folder or the name, already while typing.
  const ProcessingOptions::Formats& formats = m_processingOptions->formats;
  QString targetProblem;
  const QString base = m_runController->exportBase(&targetProblem);
  updateTargetPreview(formats, base, targetProblem);

  // The button tells why it can't be used.
  QString blocked;
  if (!formats.any()) {
    blocked = tr("Tick at least one format.");
  } else if (m_processingOptions->needsTextRecognition() && !m_ocrPanel->hasTickedLanguage()) {
    blocked = tr("Tick at least one language for the text recognition.");
  } else if (base.isEmpty()) {
    blocked = targetProblem;
  } else if (checked == 0) {
    blocked = tr("Tick the pages to export.");
  }
  m_createButton->setEnabled(!running && blocked.isEmpty());
  m_createButton->setToolTip(blocked.isEmpty() ? tr("Export the ticked pages in the chosen formats.") : blocked);
  updateQualityPanel();
}

void ExportView::updateFormatDependents() {
  const bool needsText = m_processingOptions->needsTextRecognition();
  m_ocrGroup->setEnabled(needsText);
  m_ocrPanel->setTextNeeded(needsText);
  m_compressionGroup->setEnabled(m_processingOptions->formats.pdf);
  m_qualityGroup->setEnabled(m_processingOptions->formats.pdf);
  updateControls();
}

void ExportView::saveSettings() {
  // All of them belong to the project.
  const ProcessingOptions::Formats formatsBefore = m_processingOptions->formats;
  const ProcessingOptions::Pdf pdfBefore = m_processingOptions->pdf;
  const ProcessingOptions::Ocr ocrBefore = m_processingOptions->ocr;
  m_compressionPanel->storeOptions(m_processingOptions->pdf);
  m_formatsPanel->storeOptions(*m_processingOptions);
  m_ocrPanel->storeOptions(m_processingOptions->ocr);
  if ((m_processingOptions->formats != formatsBefore) || (m_processingOptions->pdf != pdfBefore)
      || (m_processingOptions->ocr != ocrBefore)) {
    // The project changed, so it gets saved automatically like other changes.
    emit projectOptionsChanged();
    // The result of the last export no longer matches what an export would create now.
    m_showingStatus = false;
  }
  updateFormatDependents();
}

void ExportView::requestThumbnail(const int generation, const int entryIndex) {
  if (!m_thumbnailCache || (generation != m_generation) || (entryIndex >= static_cast<int>(m_entries.size()))) {
    return;
  }
  auto handler = std::make_shared<ThumbnailHandler>(this, generation, entryIndex);
  QPixmap pixmap;
  const ThumbnailPixmapCache::Status status
      = m_thumbnailCache->loadRequest(ImageId(m_entries[entryIndex].page.mainFile()), pixmap, handler);
  if (status == ThumbnailPixmapCache::LOADED) {
    showThumbnail(entryIndex, pixmap);
    m_thumbnailHandlers[entryIndex].reset();
  } else if (status == ThumbnailPixmapCache::QUEUED) {
    // The cache only keeps a weak reference.
    m_thumbnailHandlers[entryIndex] = handler;
  } else {
    m_thumbnailHandlers[entryIndex].reset();
  }
}

void ExportView::thumbnailLoaded(const int generation, const int entryIndex, const ThumbnailLoadResult& result) {
  if (generation != m_generation) {
    return;
  }
  if (result.status() == ThumbnailLoadResult::LOADED) {
    showThumbnail(entryIndex, result.pixmap());
    m_thumbnailHandlers[entryIndex].reset();
  } else if (result.status() == ThumbnailLoadResult::REQUEST_EXPIRED) {
    // The cache serves the newest requests first and drops old ones. Ask again.
    QTimer::singleShot(0, this, [this, generation, entryIndex]() { requestThumbnail(generation, entryIndex); });
  } else {
    m_thumbnailHandlers[entryIndex].reset();
  }
}

QListWidgetItem* ExportView::itemForEntry(const int entryIndex) const {
  for (int row = 0; row < m_pageList->count(); ++row) {
    QListWidgetItem* item = m_pageList->item(row);
    if (item->data(ExportPageTileDelegate::ENTRY_INDEX_ROLE).toInt() == entryIndex) {
      return item;
    }
  }
  return nullptr;
}

void ExportView::showThumbnail(const int entryIndex, const QPixmap& thumbnail) {
  if (QListWidgetItem* item = itemForEntry(entryIndex)) {
    item->setIcon(ExportPageTileDelegate::makeThumbnailIcon(m_pageList, thumbnail, m_placeholderAspect, false,
                                                            m_entries[entryIndex].page.isOutdated()));
  }
  m_thumbnailShown[entryIndex] = true;

  if (!m_placeholderAspectKnown && !thumbnail.isNull() && (thumbnail.height() > 0)) {
    // The pages of a project usually have the same proportions; draw the placeholders like them.
    m_placeholderAspectKnown = true;
    m_placeholderAspect = double(thumbnail.width()) / thumbnail.height();
    for (int i = 0; i < static_cast<int>(m_entries.size()); ++i) {
      if (!m_thumbnailShown[i]) {
        if (QListWidgetItem* item = itemForEntry(i)) {
          const ExportPage& page = m_entries[i].page;
          item->setIcon(ExportPageTileDelegate::makeThumbnailIcon(
              m_pageList, QPixmap(), m_placeholderAspect, page.kind() == ExportPage::MISSING, page.isOutdated()));
        }
      }
    }
  }
}

ProcessingOptions::Pdf ExportView::currentPdfOptions() const {
  ProcessingOptions::Pdf pdf = m_processingOptions->pdf;
  m_compressionPanel->storeOptions(pdf);
  return pdf;
}

void ExportView::updatePageSigns() {
  // Not a change by the user.
  const QSignalBlocker blocker(m_pageList);
  const ProcessingOptions::Pdf pdfOpts = currentPdfOptions();
  for (int row = 0; row < m_pageList->count(); ++row) {
    QListWidgetItem* item = m_pageList->item(row);
    const ExportQuality::PageQuality quality = ExportQuality::analyzePage(
        m_entries[item->data(ExportPageTileDelegate::ENTRY_INDEX_ROLE).toInt()].page, pdfOpts);
    item->setData(ExportPageTileDelegate::SIGN_ROLE, quality.hasWarnings() ? ExportPageTileDelegate::WARNING_SIGN
                                                     : quality.hasNotes()  ? ExportPageTileDelegate::INFORMATION_SIGN
                                                                           : ExportPageTileDelegate::NO_SIGN);
  }
  m_pageList->viewport()->update();
}

ExportQuality::QualitySummary ExportView::collectQualitySummary() const {
  std::vector<const ExportPage*> selectedPages;
  selectedPages.reserve(static_cast<size_t>(m_pageList->count()));
  for (int row = 0; row < m_pageList->count(); ++row) {
    const QListWidgetItem* item = m_pageList->item(row);
    if (item->flags().testFlag(Qt::ItemIsUserCheckable) && (item->checkState() == Qt::Checked)) {
      selectedPages.push_back(&m_entries[item->data(ExportPageTileDelegate::ENTRY_INDEX_ROLE).toInt()].page);
    }
  }
  return ExportQuality::summarize(selectedPages, currentPdfOptions());
}

void ExportView::updateQualityWarnings(const ExportQuality::QualitySummary& summary) {
  const QString sign = ExportPageTileDelegate::warningSign() + ' ';
  m_tiffWarning->setText(sign + tr("Stored with lossy compression: %1").arg(summary.tiffLossyPages));
  m_tiffWarning->setToolTip(
      tr("The PDF can't undo these losses. A lossless method in the PDF keeps them and makes the file larger than "
         "necessary. To avoid the losses, choose a lossless method in the TIFF Compression panel of the Output "
         "step and process the pages again."));
  m_qualityLayout->setRowVisible(m_tiffWarning, summary.tiffLossyPages > 0);

  QStringList pdfWarnings;
  QStringList pdfToolTips;
  if (summary.twiceLossyPages > 0) {
    pdfWarnings.push_back(sign + tr("Compressed with loss twice: %1").arg(summary.twiceLossyPages));
    pdfToolTips.push_back(
        tr("The output files of these pages are stored with lossy compression, and the PDF compresses them with "
           "loss a second time, so the losses add up. Deflate, or JPEG 2000 at quality 100, avoids the second "
           "loss."));
  }
  if (summary.posterizedAsJpegPages > 0) {
    pdfWarnings.push_back(sign + tr("Posterized, converted to full color: %1").arg(summary.posterizedAsJpegPages));
    pdfToolTips.push_back(
        tr("JPEG and JPEG 2000 convert posterized pictures to full color, which blurs the color areas and often "
           "makes the file larger. Deflate keeps the colors exactly."));
  }
  m_pdfWarning->setText(pdfWarnings.join('\n'));
  m_pdfWarning->setToolTip(pdfToolTips.join('\n'));
  m_qualityLayout->setRowVisible(m_pdfWarning, !pdfWarnings.isEmpty());
}

void ExportView::updateQualityPanel() {
  if (!m_qualityLayout) {
    return;
  }
  // Color / grayscale, posterized, black and white: the pages for each TIFF compression, and in the PDF.
  const ProcessingOptions::Pdf pdfOpts = currentPdfOptions();
  const ExportQuality::QualitySummary summary = collectQualitySummary();

  const PdfCompression compressions[3]
      = {pdfOpts.colorCompression, pdfOpts.paletteCompression, pdfOpts.bitonalCompression};
  const int qualities[3] = {pdfOpts.colorQuality, pdfOpts.paletteQuality, 100};
  for (int part = 0; part < 3; ++part) {
    QStringList methods;
    for (const auto& [compression, count] : summary.tiffCounts[part]) {
      QString method = ExportPage::tiffCompressionName(compression);
      if (ExportPage::isLossyTiffCompression(compression)) {
        method = tr("%1 (lossy)", "short").arg(method);
      }
      methods.push_back(QStringLiteral(u"%1 × %2").arg(count).arg(method));
    }
    m_tiffQuality[part]->setText(methods.join(QStringLiteral(", ")));

    QString pdfMethod = ExportQuality::pdfMethodName(compressions[part]);
    if ((part < 2) && isLossyPdfCompression(compressions[part], qualities[part])) {
      pdfMethod = tr("%1 (lossy)", "short").arg(pdfMethod);
    }
    m_pdfQuality[part]->setText(QStringLiteral(u"%1 × %2").arg(summary.pdfCounts[part]).arg(pdfMethod));

    m_qualityLayout->setRowVisible(m_tiffQuality[part], summary.pdfCounts[part] > 0);
    m_qualityLayout->setRowVisible(m_pdfQuality[part], summary.pdfCounts[part] > 0);
  }
  m_qualityLayout->setRowVisible(m_tiffNoPages, summary.pages == 0);
  m_qualityLayout->setRowVisible(m_pdfNoPages, summary.pages == 0);

  updateQualityWarnings(summary);
}  // ExportView::updateQualityPanel

void ExportView::compressionChanged() {
  saveSettings();
  updatePageSigns();
  updateQualityPanel();
}

int ExportView::checkedCount() const {
  int count = 0;
  for (int row = 0; row < m_pageList->count(); ++row) {
    const QListWidgetItem* item = m_pageList->item(row);
    if (item->flags().testFlag(Qt::ItemIsUserCheckable) && (item->checkState() == Qt::Checked)) {
      ++count;
    }
  }
  return count;
}

void ExportView::setRunning(const bool running) {
  m_pageList->setEnabled(!running);
  m_allButton->setEnabled(!running);
  m_noneButton->setEnabled(!running);
  m_folderLabel->setEnabled(!running);
  m_nameEdit->setEnabled(!running);
  m_browseButton->setEnabled(!running);
  m_optionsWidget->setEnabled(!running);
  m_progressBar->setVisible(running);
  m_createButton->setVisible(!running);
  m_cancelButton->setVisible(running);
  m_cancelButton->setEnabled(running);
  updateControls();
  emit runningChanged(running);
}
