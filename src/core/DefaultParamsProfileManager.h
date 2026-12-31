// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_DEFAULTPARAMSPROFILEMANAGER_H_
#define SCANTAILOR_CORE_DEFAULTPARAMSPROFILEMANAGER_H_


#include <foundation/NonCopyable.h>

#include <QFileInfo>
#include <QtCore/QString>
#include <list>
#include <memory>
#include <vector>

struct ProjectProfile;
class QIODevice;

class DefaultParamsProfileManager {
  DECLARE_NON_COPYABLE(DefaultParamsProfileManager)
 public:
  DefaultParamsProfileManager();

  explicit DefaultParamsProfileManager(const QString& path);

  enum LoadStatus { SUCCESS, IO_ERROR, INCOMPATIBLE_VERSION_ERROR };

  struct ProfileEntry {
    QString name;
    bool builtin = false;
  };

  struct ResolvedProfile {
    std::unique_ptr<ProjectProfile> params;
    QString canonicalName;
    bool isFile = false;
  };

  static bool isBuiltinProfileName(const QString& name);

  static QString canonicalBuiltinProfileName(const QString& name);

  static std::vector<QString> builtinProfileNames();

  std::list<QString> getProfileList() const;

  std::vector<ProfileEntry> listAvailableProfiles() const;

  std::unique_ptr<ProjectProfile> readProfile(const QString& name, LoadStatus* status = nullptr) const;

  /**
   * \brief Reads a profile from \p device, as readProfile() reads it from its file.
   */
  static std::unique_ptr<ProjectProfile> readProfile(QIODevice& device, LoadStatus* status = nullptr);

  bool writeProfile(const ProjectProfile& params, const QString& name) const;

  bool deleteProfile(const QString& name) const;

  std::unique_ptr<ProjectProfile> createDefaultProfile() const;

  std::unique_ptr<ProjectProfile> createMinimalProfile() const;

  std::unique_ptr<ProjectProfile> createBuiltinProfile(const QString& name) const;

  ResolvedProfile resolveProfile(const QString& nameOrFile) const;

  struct StartProfile {
    std::unique_ptr<ProjectProfile> params;
    /** The name of the profile used in this session. */
    QString name;
    /** The name to keep in the settings for the next start. */
    QString storedName;
  };

  /**
   * \brief The profile to start the program with.
   *
   * \param storedName The profile chosen in the settings.
   */
  StartProfile startProfile(const QString& storedName) const;

 private:
  /** The .stp file of the profile, or else its .xml file. Either may not exist. */
  QFileInfo profileFile(const QString& name) const;

  QString m_path;
};


#endif  // SCANTAILOR_CORE_DEFAULTPARAMSPROFILEMANAGER_H_
