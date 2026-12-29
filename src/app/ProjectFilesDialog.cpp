// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ProjectFilesDialog.h"
#include <utility>

#include <core/gui/CollapsibleGroupBox.h>
#include <core/gui/IconProvider.h>

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <algorithm>
#include <initializer_list>
#include <iterator>

#include "PathNames.h"
#include "ProjectFiles.h"
#include "ProjectFilesModel.h"
#include "SmartFilenameOrdering.h"

ProjectFilesDialog::ProjectFilesDialog(QWidget* parent)
    : QDialog(parent),
      m_offProjectFiles(std::make_unique<ProjectFilesModel>()),
      m_offProjectFilesSorted(std::make_unique<ProjectFilesSortingModel>(*m_offProjectFiles)),
      m_inProjectFiles(std::make_unique<ProjectFilesModel>()),
      m_inProjectFilesSorted(std::make_unique<ProjectFilesSortingModel>(*m_inProjectFiles)),
      m_loadTimerId(0),
      m_metadataLoadFailed(false),
      m_autoOutDir(true),
      m_autoProjectFile(true),
      m_existingImagesMode(false) {
  setupUi(this);
  CollapsibleGroupBox::styleGroupBoxes(this);
  introLabel->hide();

  setupIcons();

  offProjectList->setModel(m_offProjectFilesSorted.get());
  inProjectList->setModel(m_inProjectFilesSorted.get());

  connect(inpDirBrowseBtn, &QAbstractButton::clicked, this, &ProjectFilesDialog::inpDirBrowse);
  connect(outDirBrowseBtn, &QAbstractButton::clicked, this, &ProjectFilesDialog::outDirBrowse);
  connect(inpDirLine, &QLineEdit::textEdited, this, &ProjectFilesDialog::inpDirEdited);
  connect(outDirLine, &QLineEdit::textEdited, this, &ProjectFilesDialog::outDirEdited);
  connect(projectFileBrowseBtn, &QAbstractButton::clicked, this, &ProjectFilesDialog::projectFileBrowse);
  connect(projectFileLine, &QLineEdit::textEdited, this, &ProjectFilesDialog::projectFileEdited);
  connect(addToProjectBtn, &QAbstractButton::clicked, this, &ProjectFilesDialog::addToProject);
  connect(removeFromProjectBtn, &QAbstractButton::clicked, this, &ProjectFilesDialog::removeFromProject);
  connect(buttonBox, &QDialogButtonBox::accepted, this, &ProjectFilesDialog::onOK);

  // Loading local files takes a fraction of a second; the bar is shown only if it lasts longer,
  // e.g. on a network drive, so it never flashes up.
  progressBar->hide();
  m_showProgressTimer.setSingleShot(true);
  m_showProgressTimer.setInterval(500);
  connect(&m_showProgressTimer, &QTimer::timeout, progressBar, &QWidget::show);
}

ProjectFilesDialog::~ProjectFilesDialog() = default;

void ProjectFilesDialog::chooseExistingImages(const QString& dir, const std::vector<QFileInfo>& images) {
  m_existingImagesMode = true;
  setWindowTitle(tr("Images Already in the Folder"));
  introLabel->setText(
      tr("These images are already in the folder %1, but not in the project. Move those that are to be added to "
         "the project to the right.")
          .arg(QDir::toNativeSeparators(dir)));
  introLabel->show();
  for (QWidget* widget : std::initializer_list<QWidget*>{groupBox_2, groupBox, projectFileGroup, importNewScansCB}) {
    widget->hide();
  }
  groupBox_4->setTitle(tr("Files to Add"));
  // Used by removeFromProject() to decide which files may go back to the left.
  inpDirLine->setText(QDir::toNativeSeparators(dir));

  // None is chosen at first, so images are only added on purpose.
  std::vector<ProjectFilesModel::Item> items;
  items.reserve(images.size());
  for (const QFileInfo& image : images) {
    items.emplace_back(image, Qt::ItemIsSelectable | Qt::ItemIsEnabled);
  }
  m_inProjectFiles->clear();
  m_offProjectFiles->assign(std::move(items));
}

QString ProjectFilesDialog::inputDirectory() const {
  return QDir::fromNativeSeparators(sanitizePath(inpDirLine->text()));
}

QString ProjectFilesDialog::outputDirectory() const {
  return QDir::fromNativeSeparators(sanitizePath(outDirLine->text()));
}

QString ProjectFilesDialog::projectFile() const {
  return QDir::fromNativeSeparators(sanitizePath(projectFileLine->text()));
}

bool ProjectFilesDialog::isImportingNewScans() const {
  return importNewScansCB->isChecked();
}


std::vector<ImageFileInfo> ProjectFilesDialog::inProjectFiles() const {
  std::vector<ImageFileInfo> files;
  files.reserve(m_inProjectFiles->count());
  for (const ProjectFilesModel::Item& item : m_inProjectFiles->items()) {
    files.emplace_back(item.fileInfo(), item.perPageMetadata());
    files.back().setPartialReads(item.partialReads());
  }

  std::sort(files.begin(), files.end(), [](const ImageFileInfo& lhs, const ImageFileInfo& rhs) {
    return SmartFilenameOrdering()(lhs.fileInfo(), rhs.fileInfo());
  });
  return files;
}

QString ProjectFilesDialog::sanitizePath(const QString& path) {
  QString trimmed(path.trimmed());
  if (trimmed.startsWith(QChar('"')) && trimmed.endsWith(QChar('"'))) {
    trimmed.chop(1);
    if (!trimmed.isEmpty()) {
      trimmed.remove(0, 1);
    }
  }
  return trimmed;
}

void ProjectFilesDialog::inpDirBrowse() {
  QSettings settings;

  QString initialDir(inpDirLine->text());
  if (initialDir.isEmpty() || !QDir(initialDir).exists()) {
    initialDir = settings.value("lastInputDir").toString();
  }
  if (initialDir.isEmpty() || !QDir(initialDir).exists()) {
    initialDir = QDir::home().absolutePath();
  } else {
    initialDir = QDir(initialDir).absolutePath();
  }

  const QString dir(QFileDialog::getExistingDirectory(this, tr("Input Folder"), initialDir));

  if (!dir.isEmpty()) {
    setInputDir(dir);
    settings.setValue("lastInputDir", dir);
  }
}

void ProjectFilesDialog::outDirBrowse() {
  QString initialDir(outDirLine->text());
  if (initialDir.isEmpty() || !QDir(initialDir).exists()) {
    initialDir = QDir::home().absolutePath();
  }

  const QString dir(QFileDialog::getExistingDirectory(this, tr("Output Folder"), initialDir));

  if (!dir.isEmpty()) {
    setOutputDir(dir);
  }
}

void ProjectFilesDialog::inpDirEdited(const QString& text) {
  setInputDir(sanitizePath(text), /* autoAddFiles= */ false);
}

void ProjectFilesDialog::outDirEdited() {
  m_autoOutDir = false;
}

void ProjectFilesDialog::projectFileBrowse() {
  QString initialPath(projectFile());
  if (initialPath.isEmpty() || !QFileInfo(initialPath).absoluteDir().exists()) {
    initialPath = QDir::home().absolutePath();
  }

  // Overwriting is asked about when the dialog is accepted.
  const QString file(
      QFileDialog::getSaveFileName(this, tr("Project File"), initialPath,
                                   tr("ScanTailor OCR Projects") + " (" + project_files::fileNamePattern() + ')',
                                   nullptr, QFileDialog::DontConfirmOverwrite));
  if (file.isEmpty()) {
    return;
  }
  m_autoProjectFile = false;
  setProjectFile(project_files::withProjectExtension(file));
}

void ProjectFilesDialog::projectFileEdited() {
  m_autoProjectFile = false;
}

namespace {
struct FileInfoLess {
  bool operator()(const QFileInfo& lhs, const QFileInfo& rhs) const {
    if (lhs == rhs) {
      // This takes into account filesystem's case sensitivity.
      return false;
    }
    return lhs.absoluteFilePath() < rhs.absoluteFilePath();
  }
};

/** The topmost selected row of the list, or -1 if nothing is selected. */
int firstSelectedRow(const QListView* list) {
  int row = -1;
  const auto selectedIndexes = list->selectionModel()->selectedIndexes();
  for (const QModelIndex& index : selectedIndexes) {
    if ((row < 0) || (index.row() < row)) {
      row = index.row();
    }
  }
  return row;
}

/**
 * Selects the entry that took the place of the moved ones, or the last entry if they were at
 * the end, so the move button can be clicked again right away.
 */
void selectRowAfterMove(QListView* list, const int row) {
  const QAbstractItemModel* model = list->model();
  if ((row < 0) || (model->rowCount() == 0)) {
    return;
  }
  const QModelIndex index = model->index(std::min(row, model->rowCount() - 1), 0);
  list->selectionModel()->setCurrentIndex(index, QItemSelectionModel::ClearAndSelect);
}

}  // namespace

void ProjectFilesDialog::setInputDir(const QString& dir, const bool autoAddFiles) {
  // Called on every key press, too: the cursor must stay where the user is typing.
  const QString shownDir = QDir::toNativeSeparators(dir);
  if (inpDirLine->text() != shownDir) {
    const int cursorPos = inpDirLine->cursorPosition();
    inpDirLine->setText(shownDir);
    inpDirLine->setCursorPosition(std::min(cursorPos, static_cast<int>(shownDir.length())));
  }
  if (m_autoOutDir) {
    setOutputDir(project_files::defaultOutputDir(dir));
  }
  if (m_autoProjectFile) {
    setProjectFile(project_files::defaultProjectFile(dir));
  }

  QFileInfoList files(QDir(dir).entryInfoList(QDir::Files));

  {
    // Filter out files already in project.
    // Here we use simple ordering, which is OK.

    std::vector<QFileInfo> newFiles(files.begin(), files.end());
    std::vector<QFileInfo> existingFiles = m_inProjectFiles->files();
    std::sort(newFiles.begin(), newFiles.end(), FileInfoLess());
    std::sort(existingFiles.begin(), existingFiles.end(), FileInfoLess());

    files.clear();
    std::set_difference(newFiles.begin(), newFiles.end(), existingFiles.begin(), existingFiles.end(),
                        std::back_inserter(files), FileInfoLess());
  }

  std::vector<ProjectFilesModel::Item> items;
  items.reserve(files.size());
  for (const QFileInfo& file : std::as_const(files)) {
    Qt::ItemFlags flags;
    if (project_files::isImportableImage(file)) {
      flags = Qt::ItemIsSelectable | Qt::ItemIsEnabled;
    }
    items.emplace_back(file, flags);
  }

  m_offProjectFiles->assign(std::move(items));

  if (autoAddFiles && (m_inProjectFiles->count() == 0)) {
    offProjectList->selectAll();
    addToProject();
  }
}  // ProjectFilesDialog::setInputDir

void ProjectFilesDialog::setOutputDir(const QString& dir) {
  outDirLine->setText(QDir::toNativeSeparators(dir));
}

void ProjectFilesDialog::setProjectFile(const QString& file) {
  projectFileLine->setText(QDir::toNativeSeparators(file));
}

bool ProjectFilesDialog::checkProjectFile() {
  const QString file = project_files::withProjectExtension(projectFile());
  if (file != projectFile()) {
    setProjectFile(file);
  }

  const QFileInfo fileInfo(file);
  if (file.isEmpty() || !fileInfo.isAbsolute() || !fileInfo.absoluteDir().exists() || fileInfo.isDir()) {
    QMessageBox::warning(this, tr("Error"), tr("Project file is not set or its folder doesn't exist."));
    return false;
  }

  const QString invalidNameReason = path_names::invalidNewPathReason(file);
  if (!invalidNameReason.isEmpty()) {
    QMessageBox::warning(this, tr("Error"), invalidNameReason);
    return false;
  }

  if (fileInfo.exists()) {
    return QMessageBox::question(this, tr("Overwrite File?"),
                                 tr("The project file %1 already exists. Overwrite it?")
                                     .arg(QDir::toNativeSeparators(fileInfo.fileName())),
                                 QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
           == QMessageBox::Yes;
  }
  return true;
}

void ProjectFilesDialog::addToProject() {
  const int firstRow = firstSelectedRow(offProjectList);
  const QItemSelection selection(
      m_offProjectFilesSorted->mapSelectionToSource(offProjectList->selectionModel()->selection()));

  m_inProjectFiles->append(m_offProjectFiles->itemsForSelection(selection));
  m_offProjectFiles->remove(selection);
  selectRowAfterMove(offProjectList, firstRow);
}


void ProjectFilesDialog::removeFromProject() {
  const QDir inputDir(inpDirLine->text());

  const int firstRow = firstSelectedRow(inProjectList);
  const QItemSelection selection(
      m_inProjectFilesSorted->mapSelectionToSource(inProjectList->selectionModel()->selection()));

  std::vector<ProjectFilesModel::Item> items;
  for (ProjectFilesModel::Item& item : m_inProjectFiles->itemsForSelection(selection)) {
    if (item.fileInfo().dir() == inputDir) {
      items.push_back(std::move(item));
    }
  }

  m_offProjectFiles->append(std::move(items));
  m_inProjectFiles->remove(selection);
  selectRowAfterMove(inProjectList, firstRow);
}

bool ProjectFilesDialog::validateFolderName(const QDir& folder) {
  // Also for a folder that seems to exist: Windows calls "D:/Books." existing if "D:/Books" exists.
  const QString invalidNameReason = folder.isAbsolute() ? path_names::invalidNewPathReason(folder.path()) : QString();
  if (!invalidNameReason.isEmpty()) {
    QMessageBox::warning(this, tr("Error"), invalidNameReason);
  }
  return invalidNameReason.isEmpty();
}

bool ProjectFilesDialog::validateFolders(const QDir& inpDir, const QDir& outDir) {
  if (!validateFolderName(inpDir)) {
    return false;
  }
  if (!inpDir.isAbsolute() || !inpDir.exists()) {
    QMessageBox::warning(this, tr("Error"), tr("Input folder is not set or doesn't exist."));
    return false;
  }
  if (project_files::isSameFolder(inpDir.path(), outDir.path())) {
    QMessageBox::warning(this, tr("Error"), tr("Input and output folders can't be the same."));
    return false;
  }
  return validateFolderName(outDir);
}

bool ProjectFilesDialog::ensureOutputFolder(const QDir& outDir) {
  if (outDir.isAbsolute() && !outDir.exists()) {
    // Maybe create it.
    bool create = m_autoOutDir;
    if (!m_autoOutDir) {
      create = QMessageBox::question(this, tr("Create Folder?"), tr("Output folder doesn't exist. Create it?"),
                                     QMessageBox::Yes | QMessageBox::No)
               == QMessageBox::Yes;
      if (!create) {
        return false;
      }
    }
    if (create && !outDir.mkpath(outDir.path())) {
      QMessageBox::warning(this, tr("Error"), tr("Unable to create output folder."));
      return false;
    }
  }
  if (!outDir.isAbsolute() || !outDir.exists()) {
    QMessageBox::warning(this, tr("Error"), tr("Output folder is not set or doesn't exist."));
    return false;
  }
  return true;
}

void ProjectFilesDialog::onOK() {
  if (m_existingImagesMode) {
    // Choosing none of them is fine, too.
    if (m_inProjectFiles->count() == 0) {
      accept();
    } else {
      startLoadingMetadata();
    }
    return;
  }

  const QDir inpDir(inputDirectory());
  const QDir outDir(outputDirectory());
  if (!validateFolders(inpDir, outDir)) {
    return;
  }

  // After the folders, because a wrong input folder is why the list is empty. Before the project
  // file and the output folder, so nothing is asked or created for a project without files.
  // When importing new scans, the project may start empty.
  if ((m_inProjectFiles->count() == 0) && !isImportingNewScans()) {
    QMessageBox::warning(this, tr("Error"),
                         tr("The project has no files. Add at least one image file to the project."));
    return;
  }

  if (!outDir.isAbsolute()) {
    QMessageBox::warning(this, tr("Error"), tr("Output folder is not set or doesn't exist."));
    return;
  }

  if (!checkProjectFile() || !ensureOutputFolder(outDir)) {
    return;
  }

  if (m_inProjectFiles->count() == 0) {
    accept();
    return;
  }
  startLoadingMetadata();
}  // ProjectFilesDialog::onOK

void ProjectFilesDialog::setInputsEnabled(const bool enabled) {
  for (QWidget* widget : std::initializer_list<QWidget*>{
           inpDirLine, inpDirBrowseBtn, outDirLine, outDirBrowseBtn, projectFileLine, projectFileBrowseBtn,
           importNewScansCB, addToProjectBtn, removeFromProjectBtn, offProjectSelectAllBtn, inProjectSelectAllBtn,
           buttonBox->button(QDialogButtonBox::Ok)}) {
    widget->setEnabled(enabled);
  }
}

void ProjectFilesDialog::startLoadingMetadata() {
  m_inProjectFiles->prepareForLoadingFiles();

  progressBar->setMaximum(static_cast<int>(m_inProjectFiles->count()));
  setInputsEnabled(false);
  offProjectList->clearSelection();
  inProjectList->clearSelection();
  m_loadTimerId = startTimer(0);
  m_showProgressTimer.start();
  m_metadataLoadFailed = false;
}

void ProjectFilesDialog::timerEvent(QTimerEvent* event) {
  if (event->timerId() != m_loadTimerId) {
    QWidget::timerEvent(event);
    return;
  }

  switch (m_inProjectFiles->loadNextFile()) {
    case ProjectFilesModel::NO_MORE_FILES:
      finishLoadingMetadata();
      break;
    case ProjectFilesModel::LOAD_FAILED:
      m_metadataLoadFailed = true;
      // Fall through.
    case ProjectFilesModel::LOAD_OK:
      progressBar->setValue(progressBar->value() + 1);
      break;
  }
}

void ProjectFilesDialog::reject() {
  if (m_loadTimerId != 0) {
    killTimer(m_loadTimerId);
    m_loadTimerId = 0;
  }
  m_showProgressTimer.stop();
  QDialog::reject();
}

void ProjectFilesDialog::finishLoadingMetadata() {
  if (m_loadTimerId != 0) {
    killTimer(m_loadTimerId);
    m_loadTimerId = 0;
  }
  m_showProgressTimer.stop();
  progressBar->hide();

  setInputsEnabled(true);

  if (m_metadataLoadFailed) {
    progressBar->setValue(0);

    // Name the first few failed files together with the reason.
    const int maxFilesNamed = 3;
    QStringList failures;
    int numFailed = 0;
    for (const ProjectFilesModel::Item& item : m_inProjectFiles->items()) {
      if (item.status() != ProjectFilesModel::Item::STATUS_LOAD_FAILED) {
        continue;
      }
      if (++numFailed <= maxFilesNamed) {
        QString line = item.fileInfo().fileName();
        if (!item.loadError().isEmpty()) {
          line += QLatin1String(":\n    ") + item.loadError();
        }
        failures.push_back(line);
      }
    }
    if (numFailed > maxFilesNamed) {
      failures.push_back(tr("... and %n more.", "", numFailed - maxFilesNamed));
    }

    QMessageBox::warning(this, tr("Error"),
                         tr("Some of the files failed to load.\n"
                            "Either their format is not supported, or they are damaged.\n"
                            "You should remove them from the project.")
                             + QLatin1String("\n\n") + failures.join(QLatin1Char('\n')));
    return;
  }

  accept();
}

void ProjectFilesDialog::setupIcons() {
  auto& iconProvider = IconProvider::getInstance();
  addToProjectBtn->setIcon(iconProvider.getIcon("right-arrow-inscribed"));
  removeFromProjectBtn->setIcon(iconProvider.getIcon("left-arrow-inscribed"));
}
