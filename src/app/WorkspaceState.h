// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_WORKSPACESTATE_H_
#define SCANTAILOR_APP_WORKSPACESTATE_H_

#include <memory>
#include "NonCopyable.h"
#include "ProjectSession.h"
#include "ScopedIncDec.h"

class AbstractFilter;

/** GUI-thread state shared by the controllers of a single project window. */
class WorkspaceState {
  DECLARE_NON_COPYABLE(WorkspaceState)

 public:
  enum class BatchPurpose { ProcessPages, PrepareExport };

  WorkspaceState() = default;
  ProjectSession& session() { return m_session; }
  const ProjectSession& session() const { return m_session; }
  void replaceProject(const ProjectSession& project, const SelectedPage* selection = nullptr);

  // Export has no filter of its own. Keep the last filter for the transition back.
  int filterIndex() const { return m_filter; }
  const std::shared_ptr<AbstractFilter>& currentFilter() const;
  PageView currentView() const;
  void selectFilter(int index);
  bool enterExport();
  bool leaveExport();
  bool inExport() const { return m_mode == Mode::Export; }

  bool beginBatch(BatchPurpose purpose);
  void endBatch();
  bool inBatch() const { return m_mode == Mode::Batch || m_mode == Mode::BatchForExport; }
  bool preparingExport() const { return m_mode == Mode::BatchForExport; }

  bool canEdit() const { return m_mode == Mode::Filter && m_session.isLoaded(); }
  bool showImportPanel() const;
  bool canImport() const { return canEdit() && !m_importPauses; }

  /** Modal dialogs and scan insertion can run nested event loops. Only the outermost guard releases imports. */
  [[nodiscard]] ScopedIncDec<int> pauseImports() { return ScopedIncDec<int>(m_importPauses); }

  // Removing pages and batch processing change selection without moving the scan insertion anchor.
  [[nodiscard]] ScopedIncDec<int> keepScanAnchor() { return ScopedIncDec<int>(m_anchorPauses); }
  bool scanAnchorFollowsSelection() const { return !inBatch() && !m_anchorPauses; }

 private:
  enum class Mode { Filter, Batch, BatchForExport, Export };
  ProjectSession m_session = ProjectSession::createEmpty();
  int m_filter = 0;
  Mode m_mode = Mode::Filter;
  int m_importPauses = 0;
  int m_anchorPauses = 0;
};

#endif  // SCANTAILOR_APP_WORKSPACESTATE_H_
