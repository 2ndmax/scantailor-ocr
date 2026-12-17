// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "LayoutControls.h"

#include <algorithm>

#include "AlignmentControls.h"
#include "MarginPair.h"
#include "WidgetUtils.h"
#include "ui_MarginsFields.h"
#include "ui_MatchSizeFields.h"
#include "ui_OutputSizeFields.h"

namespace page_layout {
struct LayoutControls::Fields {
  Ui::MarginsFields margins;
  Ui::MatchSizeFields match;
  Ui::OutputSizeFields size;
  Ui::AlignmentFields position;
  MarginPair horizontal, vertical;
  AlignmentControls alignment;
};

LayoutControls::LayoutControls(Context context,
                               QWidget* margins,
                               QWidget* matchSize,
                               QWidget* outputSize,
                               QWidget* alignment)
    : m_ui(std::make_unique<Fields>()), m_context(context), m_links([this] { bind(); }) {
  auto& m = m_ui->margins;
  auto& s = m_ui->size;
  m.setupUi(margins);
  m_ui->match.setupUi(matchSize);
  s.setupUi(outputSize);
  m_ui->position.setupUi(alignment);
  m_ui->alignment.setup(m_ui->position, m_ui->match.matchSizeModeCB);
  m_ui->vertical.setup(m.topMarginSpinBox, m.bottomMarginSpinBox, m.topBottomLink);
  m_ui->horizontal.setup(m.leftMarginSpinBox, m.rightMarginSpinBox, m.leftRightLink);
  for (auto* field : {s.maxEnlargeSpinBox, s.minReduceSpinBox}) {
    core::WidgetUtils::setNumberFieldWidth(field, 1000);
  }
  if (context == Context::Profile) {
    for (auto* field : {m.topMarginSpinBox, m.bottomMarginSpinBox, m.leftMarginSpinBox, m.rightMarginSpinBox}) {
      field->setMinimum(0);
    }
    s.ownTargetSizeCB->setToolTip(
        tr("New projects start with this output size instead of the common size. Pages larger than this size are "
           "reduced. It applies to the whole project and can be changed in the step \"Margins\"."));
    const QString tip
        = tr("Width × height of the output pages, margins included. Pixels refer to the output resolution.");
    s.targetSizeLabel->setToolTip(tip);
    s.targetWidthSpinBox->setToolTip(tip);
    s.targetHeightSpinBox->setToolTip(tip);
  }
  bind();
}

LayoutControls::~LayoutControls() = default;

Units LayoutControls::storedUnits() const {
  return m_context == Context::Page ? MILLIMETRES : m_units;
}

void LayoutControls::load(const PageLayoutParams& params, Units units, const Dpi& dpi) {
  auto block = m_links.block();
  m_params = params;
  const auto& m = params.hardMargins;
  m_ui->horizontal.load(m.left(), m.right());
  m_ui->vertical.load(m.top(), m.bottom());
  m_ui->alignment.load(params.alignment);
  setUnits(units, dpi);
}

void LayoutControls::setUnits(Units units, const Dpi& dpi) {
  auto block = m_links.block();
  m_units = units;
  m_converter.setDpi(dpi);
  auto& m = m_ui->margins;
  auto& s = m_ui->size;
  const double widestMargin = (units == PIXELS) ? 999 : (units == MILLIMETRES) ? 99.9 : 9.99;
  const double widestSize = (units == PIXELS) ? 9999 : (units == MILLIMETRES) ? 999.9 : 99.99;
  for (auto* field : {m.topMarginSpinBox, m.bottomMarginSpinBox, m.leftMarginSpinBox, m.rightMarginSpinBox}) {
    core::WidgetUtils::setUpLengthField(field, units, widestMargin);
  }
  for (auto* field : {s.targetWidthSpinBox, s.targetHeightSpinBox}) {
    core::WidgetUtils::setUpLengthField(field, units, widestSize);
  }
  double w = OutputSizeOptions::MAX_TARGET_SIZE_MM, h = w;
  m_converter.convert(w, h, storedUnits(), units);
  s.targetWidthSpinBox->setMaximum(w);
  s.targetHeightSpinBox->setMaximum(h);
  setMargins(m_params.hardMargins, m_params.autoMargins);
  showOutputSize();
}

void LayoutControls::setMargins(const Margins& margins, bool automatic) {
  auto block = m_links.block();
  m_params.hardMargins = margins;
  m_params.autoMargins = automatic;
  auto& m = m_ui->margins;
  m.autoMargins->setChecked(automatic);
  double left = margins.left(), top = margins.top(), right = margins.right(), bottom = margins.bottom();
  m_converter.convert(left, top, storedUnits(), m_units);
  m_converter.convert(right, bottom, storedUnits(), m_units);
  m.leftMarginSpinBox->setValue(left);
  m.rightMarginSpinBox->setValue(right);
  m.topMarginSpinBox->setValue(top);
  m.bottomMarginSpinBox->setValue(bottom);
  m_ui->horizontal.refresh();
  m_ui->vertical.refresh();
  for (auto* field : {m.topMarginSpinBox, m.bottomMarginSpinBox, m.leftMarginSpinBox, m.rightMarginSpinBox}) {
    field->setEnabled(!automatic);
  }
  m.topBottomLink->setEnabled(!automatic);
  m.leftRightLink->setEnabled(!automatic);
}

bool LayoutControls::leftRightLinked() const {
  return m_ui->horizontal.linked();
}
bool LayoutControls::topBottomLinked() const {
  return m_ui->vertical.linked();
}

double LayoutControls::storedLength(double value, Qt::Orientation axis) const {
  double x = value, y = value;
  m_converter.convert(x, y, m_units, storedUnits());
  return axis == Qt::Horizontal ? x : y;
}

void LayoutControls::setOutputSize(const OutputSizeOptions& options, const QSizeF& commonSize) {
  m_params.outputSizeOptions = options;
  m_commonSize = commonSize;
  showOutputSize();
}

void LayoutControls::showOutputSize() {
  auto block = m_links.block();
  auto& s = m_ui->size;
  const auto& options = m_params.outputSizeOptions;
  const bool own = options.hasOwnTargetSize();
  s.ownTargetSizeCB->setChecked(own);
  QSizeF size = (!own && m_context == Context::Page) ? m_commonSize : options.targetSizeMM();
  m_converter.convert(size.rwidth(), size.rheight(), storedUnits(), m_units);
  s.targetWidthSpinBox->setValue(size.width());
  s.targetHeightSpinBox->setValue(size.height());
  s.targetSizeLabel->setEnabled(own);
  s.targetWidthSpinBox->setEnabled(own);
  s.targetSizeTimesLabel->setEnabled(own);
  s.targetHeightSpinBox->setEnabled(own);
  s.maxEnlargeSpinBox->setValue(options.maxEnlargePercent());
  s.minReduceSpinBox->setValue(options.minReducePercent());
}

void LayoutControls::bind() {
  const auto bindAxis = [this](MarginPair& pair, Qt::Orientation axis, auto first, auto second, auto signal) {
    const auto edit = [this, axis, first, second](MarginPair::Change change, double value) {
      // Never round an untouched margin by reading it back from its field.
      const double length = storedLength(value, axis);
      auto& margins = m_params.hardMargins;
      if (change != MarginPair::Change::Second) {
        (margins.*first)(length);
      }
      if (change != MarginPair::Change::First) {
        (margins.*second)(length);
      }
      emit marginsEdited();
    };
    pair.bind(m_links, this, edit, [this, axis, signal, edit](bool linked) {
      // In the page view the image editor reconciles linked margins at full precision.
      if (m_context == Context::Page) {
        (this->*signal)(linked);
      } else if (linked) {
        const auto& m = m_params.hardMargins;
        const double smaller = axis == Qt::Horizontal ? std::min(m.left(), m.right()) : std::min(m.top(), m.bottom());
        edit(MarginPair::Change::Both, smaller);
        setMargins(m, m_params.autoMargins);
      }
    });
  };
  bindAxis(m_ui->horizontal, Qt::Horizontal, &Margins::setLeft, &Margins::setRight,
           &LayoutControls::leftRightLinkToggled);
  bindAxis(m_ui->vertical, Qt::Vertical, &Margins::setTop, &Margins::setBottom, &LayoutControls::topBottomLinkToggled);
  m_links.bind(m_ui->margins.autoMargins, &QCheckBox::toggled, this, [this](bool on) {
    setMargins(m_params.hardMargins, on);
    emit automaticChanged(on);
  });
  const auto align = [this] {
    m_params.alignment = m_ui->alignment.value();
    m_ui->alignment.update(m_params.alignment);
    emit alignmentEdited();
  };
  for (auto* field : {m_ui->position.hAlignmentModeCB, m_ui->position.vAlignmentModeCB, m_ui->match.matchSizeModeCB}) {
    m_links.bind(field, &QComboBox::currentIndexChanged, this, align);
  }
  m_links.bind(&m_ui->alignment.buttons(), &QButtonGroup::buttonClicked, this, align);

  auto& s = m_ui->size;
  auto& options = m_params.outputSizeOptions;
  m_links.bind(s.ownTargetSizeCB, &QCheckBox::toggled, this, [this, &options](bool own) {
    options.setOwnTargetSize(own);
    if (own && options.targetSizeMM().isEmpty() && m_context == Context::Page) {
      options.setTargetSizeMM(m_commonSize);
    }
    showOutputSize();
    emit outputSizeEdited();
  });
  for (auto* field : {s.targetWidthSpinBox, s.targetHeightSpinBox}) {
    m_links.bind(field, &QDoubleSpinBox::valueChanged, this, [this, &options, field](double value) {
      if (!options.hasOwnTargetSize()) {
        return;
      }
      QSizeF size = options.targetSizeMM().expandedTo(QSizeF(0, 0));
      if (field == m_ui->size.targetWidthSpinBox) {
        size.setWidth(storedLength(value, Qt::Horizontal));
      } else {
        size.setHeight(storedLength(value, Qt::Vertical));
      }
      options.setTargetSizeMM(size);
      emit outputSizeEdited();
    });
  }
  m_links.bind(s.maxEnlargeSpinBox, &QSpinBox::valueChanged, this, [this, &options](int value) {
    options.setMaxEnlargePercent(value);
    emit outputSizeEdited();
  });
  m_links.bind(s.minReduceSpinBox, &QSpinBox::valueChanged, this, [this, &options](int value) {
    options.setMinReducePercent(value);
    emit outputSizeEdited();
  });
}
}  // namespace page_layout
