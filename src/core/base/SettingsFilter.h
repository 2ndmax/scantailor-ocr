// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_SETTINGSFILTER_H_
#define SCANTAILOR_CORE_SETTINGSFILTER_H_

#include "AbstractFilter.h"
#include "ImageSettings.h"
#include "ProjectIdWriter.h"

template <typename Settings>
class SettingsFilter : public AbstractFilter {
 public:
  const std::shared_ptr<Settings>& settings() const { return m_settings; }

  PageView getView() const override { return m_view; }

  void performRelinking(const AbstractRelinker& relinker) override;

  void loadSettings(const ProjectIdReader& reader, const QDomElement& filters) override;

 protected:
  SettingsFilter(const char* tag, PageView view) : m_tag(tag), m_view(view) {}

  const std::shared_ptr<Settings> m_settings = std::make_shared<Settings>();
  const char* const m_tag;

 private:
  const PageView m_view;
};

template <typename Settings>
void SettingsFilter<Settings>::performRelinking(const AbstractRelinker& relinker) {
  m_settings->performRelinking(relinker);
}

template <typename Settings>
void SettingsFilter<Settings>::loadSettings(const ProjectIdReader& reader, const QDomElement& filters) {
  m_settings->load(reader, filters.namedItem(m_tag).toElement());
}

// Orientation and deskew also persist per-page threshold and polarity information.
template <typename Settings>
class ImageSettingsFilter : public SettingsFilter<Settings> {
 public:
  const std::shared_ptr<ImageSettings>& imageSettings() const { return m_imageSettings; }

  void performRelinking(const AbstractRelinker& relinker) override {
    SettingsFilter<Settings>::performRelinking(relinker);
    m_imageSettings->performRelinking(relinker);
  }

  void loadSettings(const ProjectIdReader& reader, const QDomElement& filters) override {
    const auto filter = filters.namedItem(this->m_tag).toElement();
    this->m_settings->load(reader, filter);
    m_imageSettings->load(reader, filter.namedItem("image-settings").toElement());
  }

 protected:
  using SettingsFilter<Settings>::SettingsFilter;

  void saveImageSettings(const ProjectIdWriter& writer, QDomDocument& doc, QDomElement& filter) const {
    auto images = doc.createElement("image-settings");
    writer.writePageParams(doc, images, *m_imageSettings, QStringLiteral("image-params"));
    filter.appendChild(images);
  }

  const std::shared_ptr<ImageSettings> m_imageSettings = std::make_shared<ImageSettings>();
};

#endif  // SCANTAILOR_CORE_SETTINGSFILTER_H_
