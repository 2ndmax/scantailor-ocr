// Copyright (C) 2020  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_CONNECTIONMANAGER_H_
#define SCANTAILOR_CORE_CONNECTIONMANAGER_H_

#include <QObject>
#include <functional>
#include <utility>
#include <vector>

// Suspend only the edit handlers during a UI refresh. Other observers stay connected.
class ConnectionManager {
 public:
  explicit ConnectionManager(std::function<void()> setup) : m_setup(std::move(setup)) {}

  template <typename... Args>
  void bind(Args&&... args) {
    m_connections.push_back(QObject::connect(std::forward<Args>(args)...));
  }

  class ScopedBlock {
   public:
    explicit ScopedBlock(ConnectionManager& owner) : m_owner(owner), m_restore(!owner.m_connections.empty()) {
      for (const auto& connection : owner.m_connections) {
        QObject::disconnect(connection);
      }
      owner.m_connections.clear();
    }

    ~ScopedBlock() {
      // Only the outer block disconnected handlers.
      if (m_restore) {
        m_owner.m_setup();
      }
    }

    ScopedBlock(const ScopedBlock&) = delete;
    ScopedBlock& operator=(const ScopedBlock&) = delete;

   private:
    ConnectionManager& m_owner;
    bool m_restore;
  };

  [[nodiscard]] ScopedBlock block() { return ScopedBlock(*this); }

 private:
  std::function<void()> m_setup;
  std::vector<QMetaObject::Connection> m_connections;
};

#endif  // SCANTAILOR_CORE_CONNECTIONMANAGER_H_
