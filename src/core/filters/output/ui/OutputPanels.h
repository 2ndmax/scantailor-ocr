// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_OUTPUTPANELS_H_
#define SCANTAILOR_OUTPUT_OUTPUTPANELS_H_

#include <QWidget>
#include <memory>

#include "../ColorParams.h"
#include "../DepthPerception.h"
#include "../DewarpingOptions.h"
#include "../PictureShapeOptions.h"
#include "../SplittingOptions.h"
#include "Dpi.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QSlider;

namespace output {
namespace Ui {
class ColorModePanel;
class FillingPanel;
class PictureShapePanel;
class SplittingPanel;
class DewarpingPanel;
}  // namespace Ui

class ColorModePanel : public QWidget {
  Q_OBJECT
 public:
  explicit ColorModePanel(QWidget* parent = nullptr);
  ~ColorModePanel() override;

  enum class MixedIllumination { KeepColor, ClearColor };
  void load(const ColorParams& params, MixedIllumination policy);
  void save(ColorParams& params) const;
  ColorMode mode() const;

 signals:
  void modeChanged(output::ColorMode mode);
  void illuminationEdited();
  void grayscaleChanged(bool on);

 private:
  void refresh();
  MixedIllumination m_policy = MixedIllumination::KeepColor;
  bool m_bwNormalize = false;
  bool m_colorNormalize = false;
  std::unique_ptr<Ui::ColorModePanel> m_ui;
};

class FillingPanel : public QWidget {
  Q_OBJECT
 public:
  explicit FillingPanel(QWidget* parent = nullptr);
  ~FillingPanel() override;

  void load(const ColorCommonOptions& options);
  void save(ColorCommonOptions& options) const;
  void setColorMode(ColorMode mode);

 signals:
  void edited();

 private:
  std::unique_ptr<Ui::FillingPanel> m_ui;
};

class PictureShapePanel : public QWidget {
  Q_OBJECT
 public:
  explicit PictureShapePanel(QWidget* parent = nullptr);
  ~PictureShapePanel() override;

  void load(const PictureShapeOptions& options);
  PictureShapeOptions value() const;

 signals:
  void edited(bool delay);

 private:
  void refresh();
  std::unique_ptr<Ui::PictureShapePanel> m_ui;
};

class SplittingPanel : public QWidget {
  Q_OBJECT
 public:
  explicit SplittingPanel(QWidget* parent = nullptr);
  ~SplittingPanel() override;

  void load(const SplittingOptions& options);
  SplittingOptions value() const;

 signals:
  void edited();

 private:
  void refresh();
  std::unique_ptr<Ui::SplittingPanel> m_ui;
};

class DewarpingPanel : public QWidget {
  Q_OBJECT
 public:
  explicit DewarpingPanel(QWidget* parent = nullptr);
  ~DewarpingPanel() override;

  enum class Results { Hide, Show };
  void load(const DewarpingOptions& options, const DepthPerception& depth, Results results);
  DewarpingOptions value() const;
  DepthPerception depthPerception() const;

 signals:
  void edited();
  void depthChanged(double value, bool dragging);
  void depthReleased();

 private:
  void refresh();
  DewarpingOptions m_options;
  std::unique_ptr<Ui::DewarpingPanel> m_ui;
};

class DpiPanel : public QWidget {
  Q_OBJECT
 public:
  explicit DpiPanel(QWidget* parent = nullptr);

  void setProfileMode();
  void load(const Dpi& dpi);
  Dpi value() const { return m_dpi; }

 signals:
  void edited(const Dpi& dpi);

 private:
  void onEdited();

  QComboBox* m_selector = nullptr;
  Dpi m_dpi;
  bool m_checking = false;
};

class DespecklePanel : public QWidget {
  Q_OBJECT
 public:
  explicit DespecklePanel(QWidget* parent = nullptr);

  void setProfileMode();
  void load(double level);
  double value() const;

 signals:
  void edited(double level, bool delay);

 private:
  void setSliderEnabled(bool enabled);

  QCheckBox* m_checkBox = nullptr;
  QLabel* m_valueLabel = nullptr;
  QSlider* m_slider = nullptr;
};

void applyColorModeAvailability(ColorMode colorMode,
                                QWidget* thresholdOptions,
                                QWidget* despecklePanel,
                                QWidget* pictureShapeOptions,
                                QWidget* splittingOptions,
                                FillingPanel* fillingOptions);
}  // namespace output
#endif  // SCANTAILOR_OUTPUT_OUTPUTPANELS_H_
