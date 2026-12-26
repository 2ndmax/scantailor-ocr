// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "RelinkingModel.h"


#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QWaitCondition>
#include <algorithm>
#include <array>
#include <boost/multi_index/hashed_index.hpp>
#include <boost/multi_index/member.hpp>
#include <boost/multi_index/sequenced_index.hpp>
#include <boost/multi_index_container.hpp>
#include <cassert>

#include "OutOfMemoryHandler.h"
#include "PayloadEvent.h"
#include "StateIcon.h"

/**
 * A status request targets either a file (target >= 0, the index into m_items)
 * or a folder node (target < 0, see groupTarget()).
 */
class RelinkingModel::StatusUpdateResponse {
 public:
  StatusUpdateResponse(const QString& path, int target, Status status)
      : m_path(path), m_target(target), m_status(status) {}

  const QString& path() const { return m_path; }

  int target() const { return m_target; }

  Status status() const { return m_status; }

 private:
  QString m_path;
  int m_target;
  Status m_status;
};


class RelinkingModel::StatusUpdateThread : private QThread {
 public:
  explicit StatusUpdateThread(RelinkingModel* owner);

  /** This will signal the thread to stop and wait for it to happen. */
  ~StatusUpdateThread() override;

  /**
   * Requests are served from last to first.
   * Requesting the same item multiple times will just move the existing
   * record to the top of the stack.
   */
  void requestStatusUpdate(const QString& path, int target);

 private:
  struct Task {
    QString path;
    int target;
    QString key;

    /**< Different targets may share a path, so a task is identified by both. */

    Task(const QString& p, int t) : path(p), target(t), key(QString::number(t) + QChar('|') + p) {}
  };

  class HashedByKeyTag;
  class OrderedByPriorityTag;

  using TaskList = boost::multi_index_container<
      Task,
      boost::multi_index::indexed_by<
          boost::multi_index::hashed_unique<boost::multi_index::tag<HashedByKeyTag>,
                                            boost::multi_index::member<Task, QString, &Task::key>,
                                            std::hash<QString>>,
          boost::multi_index::sequenced<boost::multi_index::tag<OrderedByPriorityTag>>>>;

  using TasksByKey = TaskList::index<HashedByKeyTag>::type;
  using TasksByPriority = TaskList::index<OrderedByPriorityTag>::type;

  void run() override;

  RelinkingModel* m_owner;
  TaskList m_tasks;
  TasksByKey& m_tasksByKey;
  TasksByPriority& m_tasksByPriority;
  QString m_keyBeingProcessed;
  QMutex m_mutex;
  QWaitCondition m_cond;
  bool m_exiting;
};


namespace {
int groupTarget(const int group) {
  return -1 - group;
}
}  // namespace

class RelinkingModel::LiveRelinker : public AbstractRelinker {
 public:
  void setTarget(std::shared_ptr<AbstractRelinker> target) { m_target = std::move(target); }

  QString substitutionPathFor(const RelinkablePath& path) const override {
    return m_target ? m_target->substitutionPathFor(path) : path.normalizedPath();
  }

 private:
  std::shared_ptr<AbstractRelinker> m_target;
};

/*============================ RelinkingModel =============================*/

RelinkingModel::RelinkingModel()
    : m_relinker(std::make_shared<LiveRelinker>()), m_statusUpdateThread(std::make_unique<StatusUpdateThread>(this)) {
  updateRelinker();
}

RelinkingModel::~RelinkingModel() = default;

std::shared_ptr<AbstractRelinker> RelinkingModel::relinker() const {
  return m_relinker;
}

QModelIndex RelinkingModel::index(const int row, const int column, const QModelIndex& parent) const {
  if (!hasIndex(row, column, parent)) {
    return QModelIndex();
  }
  if (!parent.isValid()) {
    return createIndex(row, column, quintptr(0));
  }
  // A file node keeps (its folder node + 1) as the internal id.
  return createIndex(row, column, quintptr(parent.row()) + 1);
}

QModelIndex RelinkingModel::parent(const QModelIndex& child) const {
  if (!child.isValid() || (child.internalId() == 0)) {
    return QModelIndex();
  }
  return groupIndex(static_cast<int>(child.internalId()) - 1);
}

int RelinkingModel::rowCount(const QModelIndex& parent) const {
  if (!parent.isValid()) {
    return static_cast<int>(m_groups.size());
  }
  if ((parent.column() == 0) && (parent.internalId() == 0)) {
    return static_cast<int>(m_groups[parent.row()].items.size());
  }
  return 0;
}

int RelinkingModel::columnCount(const QModelIndex& /*parent*/) const {
  return 2;
}

QVariant RelinkingModel::data(const QModelIndex& index, const int role) const {
  if (!index.isValid()) {
    return QVariant();
  }

  if (index.internalId() == 0) {
    const Group& group = m_groups[index.row()];
    switch (role) {
      case TypeRole:
        return RelinkablePath::Dir;
      case PathRole:
        return group.dir;
      case HasMissingRole:
        return (group.status == Missing) || (missingCountInGroup(group) > 0);
      case Qt::DisplayRole:
        if (index.column() == 0) {
          return toDisplayPath(group.dir);
        }
        if (m_groups.size() <= 1) {
          return QVariant();
        }
        return QCoreApplication::translate("RelinkingModel", "%1 of %2 missing")
            .arg(missingCountInGroup(group))
            .arg(static_cast<int>(group.items.size()));
      case Qt::ToolTipRole:
        return toDisplayPath(group.dir);
      case Qt::DecorationRole:
        if (index.column() == 0) {
          return stateIcon(groupState(group));
        }
        break;
      case Qt::TextAlignmentRole:
        if (index.column() == 1) {
          return int(Qt::AlignRight | Qt::AlignVCenter);
        }
        break;
      default:
        break;
    }
    return QVariant();
  }

  const Group& group = m_groups[index.internalId() - 1];
  const int fileIdx = group.items[index.row()];
  const ProjectRelinker::FileItem& fileItem = m_planner.files()[fileIdx];
  const FileState& state = m_fileStates[fileIdx];
  switch (role) {
    case TypeRole:
      return RelinkablePath::File;
    case PathRole:
      return fileItem.path;
    case HasMissingRole:
      return state.status == Missing;
    case Qt::DisplayRole:
      if (index.column() == 0) {
        // A file relinked on its own may have left the folder of its node.
        if (parentDir(fileItem.path) == group.dir) {
          return fileItem.path.mid(group.dir.length() + 1);
        }
        return toDisplayPath(fileItem.path);
      }
      break;
    case Qt::ToolTipRole:
      return toDisplayPath(fileItem.path);
    case Qt::DecorationRole:
      if (index.column() == 0) {
        switch (state.status) {
          case Exists:
            return stateIcon(AllPresent);
          case Missing:
            return stateIcon(FolderMissing);
          case StatusUpdatePending:
            return stateIcon(StatePending);
        }
      }
      break;
    default:
      break;
  }
  return QVariant();
}

void RelinkingModel::addPath(const RelinkablePath& path) {
  if (!m_planner.addPath(path)) {
    return;
  }
  if (path.type() == RelinkablePath::Dir) {
    return;
  }

  const int fileIdx = static_cast<int>(m_fileStates.size());
  const QString dir(parentDir(path.normalizedPath()));
  auto it = m_groupByOrigDir.find(dir);
  if (it == m_groupByOrigDir.end()) {
    const int groupIdx = static_cast<int>(m_groups.size());
    beginInsertRows(QModelIndex(), groupIdx, groupIdx);
    m_groups.emplace_back(dir);
    m_groupByOrigDir.emplace(dir, groupIdx);
    endInsertRows();
    requestGroupStatusUpdate(groupIdx);
    it = m_groupByOrigDir.find(dir);
  }

  const int groupIdx = it->second;
  Group& group = m_groups[groupIdx];
  const int pos = static_cast<int>(group.items.size());

  beginInsertRows(groupIndex(groupIdx), pos, pos);
  FileState state;
  state.group = groupIdx;
  state.posInGroup = pos;
  m_fileStates.push_back(state);
  group.items.push_back(fileIdx);
  endInsertRows();

  requestItemStatusUpdate(fileIdx);
}

bool RelinkingModel::replacePrefix(const QString& prefix,
                                   const QString& replacement,
                                   const RelinkablePath::Type type,
                                   Merge* merge) {
  // Keep local copies because signals emitted below can mutate the caller's strings
  // (e.g. RelinkingDialog's m_nodePath) while these values are still in use.
  const QString prefixCopy = prefix;
  const QString replacementCopy = replacement;

  const auto match
      = (type == RelinkablePath::File) ? ProjectRelinker::PrefixMatch::File : ProjectRelinker::PrefixMatch::Dir;
  std::vector<size_t> changedFiles;
  if (!m_planner.replacePrefix(prefixCopy, replacementCopy, merge, match, &changedFiles)) {
    return false;
  }

  std::set<int> changedGroups;
  for (const size_t idx : changedFiles) {
    const int i = static_cast<int>(idx);
    requestItemStatusUpdate(i);  // This sets status to StatusUpdatePending.
    emitItemChanged(i);
    if (m_fileStates[i].group >= 0) {
      changedGroups.insert(m_fileStates[i].group);
    }
  }

  if (type == RelinkablePath::Dir) {
    const QString normPrefix = RelinkablePath::normalize(prefixCopy);
    const QString normReplacement = RelinkablePath::normalize(replacementCopy);
    if (!normPrefix.isEmpty() && !normReplacement.isEmpty()) {
      applyReplacedGroupPrefixes(normPrefix, normReplacement, changedGroups);
    }
  }

  for (const int g : changedGroups) {
    emitGroupChanged(g);
  }

  updateRelinker();
  return true;
}  // RelinkingModel::replacePrefix

void RelinkingModel::applyReplacedGroupPrefixes(const QString& prefix,
                                                const QString& replacement,
                                                std::set<int>& changedGroups) {
  for (int g = 0; g < static_cast<int>(m_groups.size()); ++g) {
    if (ProjectRelinker::replaceDirPrefix(m_groups[g].dir, prefix, replacement)) {
      requestGroupStatusUpdate(g);
      changedGroups.insert(g);
      // The display of files depends on the folder path.
      for (const int i : m_groups[g].items) {
        emitItemChanged(i);
      }
    }
  }
}

void RelinkingModel::updateRelinker() {
  // The relinker handed out by relinker() stays the same object; only its mappings are replaced.
  m_relinker->setTarget(m_planner.buildRelinker());
}

QString RelinkingModel::outputDir() const {
  return m_planner.outputDir();
}

void RelinkingModel::setOutputDir(const QString& path) {
  if (!m_planner.hasOutputDir()) {
    return;
  }
  m_planner.setOutputDir(path);
  updateRelinker();
}

int RelinkingModel::fileCount() const {
  return static_cast<int>(m_planner.files().size());
}

int RelinkingModel::missingFileCount() const {
  int count = 0;
  for (const Group& group : m_groups) {
    count += missingCountInGroup(group);
  }
  return count;
}

bool RelinkingModel::isStatusUpdatePending() const {
  for (const Group& group : m_groups) {
    if (group.status == StatusUpdatePending) {
      return true;
    }
  }
  for (const FileState& state : m_fileStates) {
    if ((state.group >= 0) && (state.status == StatusUpdatePending)) {
      return true;
    }
  }
  return false;
}

bool RelinkingModel::isPartiallyMissingFolder(const QModelIndex& index) const {
  if (!index.isValid() || (index.internalId() != 0)) {
    return false;
  }
  return groupState(m_groups[index.row()]) == SomeMissing;
}

QPixmap RelinkingModel::stateIcon(const State state) {
  static const std::array<StateIcon::Color, 4> colors{StateIcon::Green, StateIcon::Yellow, StateIcon::Red,
                                                      StateIcon::None};
  return StateIcon::pixmap(colors[state]);
}

QString RelinkingModel::toDisplayPath(const QString& path) {
  if (path.startsWith(QChar('/')) && !path.startsWith(QLatin1String("//"))) {
    // "//" indicates a network path
    return path;
  }
  return QDir::toNativeSeparators(path);
}

QString RelinkingModel::parentDir(const QString& path) {
  return path.left(path.lastIndexOf(QChar('/')));
}

QModelIndex RelinkingModel::groupIndex(const int group, const int column) const {
  return createIndex(group, column, quintptr(0));
}

QModelIndex RelinkingModel::itemIndex(const int item, const int column) const {
  const FileState& state = m_fileStates[item];
  if (state.group < 0) {
    return QModelIndex();
  }
  return createIndex(state.posInGroup, column, quintptr(state.group) + 1);
}

void RelinkingModel::emitGroupChanged(const int group) {
  emit dataChanged(groupIndex(group, 0), groupIndex(group, 1));
}

void RelinkingModel::emitItemChanged(const int item) {
  if (m_fileStates[item].group >= 0) {
    emit dataChanged(itemIndex(item, 0), itemIndex(item, 1));
  }
}

int RelinkingModel::missingCountInGroup(const Group& group) const {
  int count = 0;
  for (const int i : group.items) {
    if (m_fileStates[i].status == Missing) {
      ++count;
    }
  }
  return count;
}

RelinkingModel::State RelinkingModel::groupState(const Group& group) const {
  if (group.status == Missing) {
    return FolderMissing;
  }
  if (group.status == StatusUpdatePending) {
    return StatePending;
  }
  bool pending = false;
  for (const int i : group.items) {
    if (m_fileStates[i].status == Missing) {
      return SomeMissing;
    }
    if (m_fileStates[i].status == StatusUpdatePending) {
      pending = true;
    }
  }
  return pending ? StatePending : AllPresent;
}

void RelinkingModel::requestItemStatusUpdate(const int item) {
  m_fileStates[item].status = StatusUpdatePending;
  m_statusUpdateThread->requestStatusUpdate(m_planner.files()[item].path, item);
}

void RelinkingModel::requestGroupStatusUpdate(const int group) {
  Group& gr = m_groups[group];
  gr.status = StatusUpdatePending;
  m_statusUpdateThread->requestStatusUpdate(gr.dir, groupTarget(group));
}

void RelinkingModel::customEvent(QEvent* event) {
  using ResponseEvent = PayloadEvent<StatusUpdateResponse>;
  auto* evt = dynamic_cast<ResponseEvent*>(event);
  assert(evt);
  if (!evt) {
    QAbstractItemModel::customEvent(event);
    return;
  }

  const StatusUpdateResponse& response = evt->payload();
  const int target = response.target();

  // A response for a path that has been relinked in the meantime is out of date.
  if (target < 0) {
    const int g = groupTarget(target);
    if ((g >= int(m_groups.size())) || (m_groups[g].dir != response.path())) {
      return;
    }
    m_groups[g].status = response.status();
    emitGroupChanged(g);
    return;
  }

  if ((target >= int(m_fileStates.size())) || (m_planner.files()[target].path != response.path())) {
    return;
  }

  FileState& state = m_fileStates[target];
  state.status = response.status();
  emitItemChanged(target);
  if (state.group >= 0) {
    emitGroupChanged(state.group);
  }
}

/*========================== StatusUpdateThread =========================*/

RelinkingModel::StatusUpdateThread::StatusUpdateThread(RelinkingModel* owner)
    : QThread(owner),
      m_owner(owner),
      m_tasks(),
      m_tasksByKey(m_tasks.get<HashedByKeyTag>()),
      m_tasksByPriority(m_tasks.get<OrderedByPriorityTag>()),
      m_exiting(false) {}

RelinkingModel::StatusUpdateThread::~StatusUpdateThread() {
  {
    QMutexLocker locker(&m_mutex);
    m_exiting = true;
  }

  m_cond.wakeAll();
  wait();
}

void RelinkingModel::StatusUpdateThread::requestStatusUpdate(const QString& path, int target) {
  const QMutexLocker locker(&m_mutex);
  if (m_exiting) {
    return;
  }

  const Task newTask(path, target);
  if (newTask.key == m_keyBeingProcessed) {
    // This task is currently in progress.
    return;
  }

  const std::pair<TasksByKey::iterator, bool> ins(m_tasksByKey.insert(newTask));

  // Whether inserted or being already there, move it to the front of priority queue.
  m_tasksByPriority.relocate(m_tasksByPriority.end(), m_tasks.project<OrderedByPriorityTag>(ins.first));

  if (!isRunning()) {
    start();
  }

  m_cond.wakeOne();
}

void RelinkingModel::StatusUpdateThread::run() try {
  const QMutexLocker locker(&m_mutex);

  class MutexUnlocker {
   public:
    explicit MutexUnlocker(QMutex* mutex) : m_mutex(mutex) { mutex->unlock(); }

    ~MutexUnlocker() { m_mutex->lock(); }

   private:
    QMutex* const m_mutex;
  };


  // Fixed without a test: waking a sleeping worker and setting m_exiting before it re-acquires
  // m_mutex let run() start another QFile::exists() call — StatusUpdateThread is private and
  // exposes no hook to pause between wakeOne() and re-locking m_mutex.
  while (!m_exiting) {
    while (!m_exiting && m_tasks.empty()) {
      m_cond.wait(&m_mutex);
    }

    if (m_exiting) {
      break;
    }

    const Task task(m_tasksByPriority.front());
    m_keyBeingProcessed = task.key;
    m_tasksByPriority.pop_front();

    {
      const MutexUnlocker unlocker(&m_mutex);

      const bool exists = QFile::exists(task.path);
      const StatusUpdateResponse response(task.path, task.target, exists ? Exists : Missing);
      QCoreApplication::postEvent(m_owner, new PayloadEvent<StatusUpdateResponse>(response));
    }

    m_keyBeingProcessed.clear();
  }
}  // RelinkingModel::StatusUpdateThread::run

catch (const std::bad_alloc&) {
  OutOfMemoryHandler::instance().handleOutOfMemorySituation();
}

/*================================ Group ================================*/

RelinkingModel::Group::Group(const QString& folder) : dir(folder), status(StatusUpdatePending) {}
