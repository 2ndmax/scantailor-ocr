// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "WorkspaceState.h"

#include <cassert>
#include "AbstractFilter.h"
#include "StageSequence.h"

void WorkspaceState::replaceProject(const ProjectSession& project, const SelectedPage* selection) {
  // The window must stop the workers and detach the old export view before switching projects.
  assert(m_mode == Mode::Filter);
  const SelectedPage selected = selection ? *selection : m_session.selectedPage;
  m_session = project;
  m_session.selectedPage = selected;
  m_filter = 0;
}

const std::shared_ptr<AbstractFilter>& WorkspaceState::currentFilter() const {
  return m_session.stages->filterAt(m_filter);
}

PageView WorkspaceState::currentView() const {
  return currentFilter()->getView();
}

void WorkspaceState::selectFilter(int index) {
  assert(m_mode == Mode::Filter);
  m_filter = index;
}

bool WorkspaceState::enterExport() {
  if (!canEdit()) {
    return false;
  }
  m_mode = Mode::Export;
  return true;
}

bool WorkspaceState::leaveExport() {
  if (!inExport()) {
    return false;
  }
  m_mode = Mode::Filter;
  return true;
}

bool WorkspaceState::beginBatch(BatchPurpose purpose) {
  if (!canEdit()) {
    return false;
  }
  m_mode = purpose == BatchPurpose::PrepareExport ? Mode::BatchForExport : Mode::Batch;
  return true;
}

void WorkspaceState::endBatch() {
  assert(inBatch());
  m_mode = Mode::Filter;
}

bool WorkspaceState::showImportPanel() const {
  return canEdit() && m_filter == StageSequence::fixOrientationFilterIdx();
}
