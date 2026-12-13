// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "BlackWhiteOptions.h"

#include <foundation/Utils.h>

#include <QDomDocument>
#include <QStringView>
#include <iterator>
#include <algorithm>
#include <cmath>

#include "XmlUnmarshaller.h"

using namespace foundation;

namespace output {
namespace {
int intFromXml(const QDomElement& el, const QString& name, const int fallback) {
  bool ok = false;
  const int value = el.attribute(name).toInt(&ok);
  return ok ? value : fallback;
}

// A window size below the minimum (also a missing one) can't come from the program, and most
// binarization methods refuse one of 0 or less, which fails the page.
int windowSizeFromXml(const QDomElement& el, const QString& name, const int fallback) {
  const int size = intFromXml(el, name, fallback);
  return (size >= BlackWhiteOptions::MIN_WINDOW_SIZE) ? size : fallback;
}

// The fields go from 0 to 255; only a damaged or hand-edited file holds other bounds. Converted to a
// byte they wrapped around to another threshold, and the upper bound + 1 overflowed at INT_MAX.
int boundFromXml(const QDomElement& el, const QString& name, const QString& advancedName, const int fallback) {
  return std::clamp(intFromXml(el, name, intFromXml(el, advancedName, fallback)), 0, 255);
}

// Far beyond what the fields allow (delta up to 100, strength up to 9.99), so that no file made by a
// program loses its value. A larger one overflows the threshold or doesn't fit a float.
constexpr double LARGEST_PLAUSIBLE_DELTA_OR_STRENGTH = 1000.0;

int deltaFromXml(const QDomElement& el, const QString& name, const int fallback) {
  const int delta = intFromXml(el, name, fallback);
  return (std::abs(static_cast<double>(delta)) <= LARGEST_PLAUSIBLE_DELTA_OR_STRENGTH) ? delta : fallback;
}

double strengthFromXml(const QDomElement& el, const QString& name, const double fallback) {
  const double strength = XmlUnmarshaller::number(el, name, fallback);
  return (std::abs(strength) <= LARGEST_PLAUSIBLE_DELTA_OR_STRENGTH) ? strength : fallback;
}

// XML and the CLI share names. Advanced stored strengths in one of two attributes;
// Experimental used half the window size as its radius.
struct MethodSpec {
  BinarizationMethod method;
  QStringView name;
  double coefficient;
  int window = BlackWhiteOptions::DEFAULT_WINDOW_SIZE;
  bool usesWolfCoef = false;
};

constexpr MethodSpec methods[] = {
    {T_OTSU, u"otsu", 0.34},
    {T_SAUVOLA, u"sauvola", 0.34},
    {T_WOLF, u"wolf", 0.3, BlackWhiteOptions::DEFAULT_WINDOW_SIZE, true},
    {T_FOX, u"fox", 0.3, BlackWhiteOptions::DEFAULT_WINDOW_SIZE, true},
    {T_WINDOW, u"window", 0.3, BlackWhiteOptions::DEFAULT_WINDOW_SIZE, true},
    {T_BRADLEY, u"bradley", 0.34},
    {T_GRAD, u"grad", 0.3, BlackWhiteOptions::DEFAULT_WINDOW_SIZE, true},
    {T_EDGEPLUS, u"edgeplus", 0.34},
    {T_BLURDIV, u"blurdiv", 0.34},
    {T_EDGEDIV, u"edgediv", 0.34},
    {T_GATOS, u"gatos", 0.2},
    {T_NICK, u"nick", 0.1},
    {T_SINGH, u"singh", 0.3},
    {T_ROBUST, u"robust", 0.2, 40},
    {T_MULTISCALE, u"multiscale", 0.2, 40},
};

static_assert(std::size(methods) == BlackWhiteOptions::METHOD_COUNT);
static_assert([] {
  for (int i = 0; i < BlackWhiteOptions::METHOD_COUNT; ++i) {
    if (methods[i].method != i) {
      return false;
    }
  }
  return true;
}(), "Method specifications must follow BinarizationMethod order");

const MethodSpec& methodSpec(const BinarizationMethod method) {
  return methods[static_cast<unsigned>(method) < BlackWhiteOptions::METHOD_COUNT ? method : T_OTSU];
}

// Files of ScanTailor Advanced hold one set of values as attributes of the element. They count for
// the method set for the page.
BlackWhiteOptions::MethodValues valuesFromAttributes(const QDomElement& el, const BinarizationMethod method) {
  const BlackWhiteOptions::MethodValues defaults = BlackWhiteOptions::defaultValues(method);
  return {deltaFromXml(el, "thresholdAdj", defaults.thresholdAdjustment),
          strengthFromXml(el, methodSpec(method).usesWolfCoef ? "wolfCoef" : "sauvolaCoef", defaults.coef),
          windowSizeFromXml(el, "windowSize", defaults.windowSize)};
}

BlackWhiteOptions::MethodValues valuesFromMethodElement(const QDomElement& el, const BinarizationMethod method) {
  const BlackWhiteOptions::MethodValues defaults = BlackWhiteOptions::defaultValues(method);
  return {deltaFromXml(el, "delta", defaults.thresholdAdjustment), strengthFromXml(el, "coef", defaults.coef),
          windowSizeFromXml(el, "window", defaults.windowSize)};
}
}  // namespace

BlackWhiteOptions::MethodValues BlackWhiteOptions::defaultValues(const BinarizationMethod method) {
  const auto& spec = methodSpec(method);
  return {0, spec.coefficient, spec.window};
}

BlackWhiteOptions::BlackWhiteOptions() {
  setAllValuesToDefaults();
}

BlackWhiteOptions::BlackWhiteOptions(const QDomElement& el)
    : m_savitzkyGolaySmoothingEnabled(el.attribute("savitzkyGolaySmoothing") == "1"),
      m_morphologicalSmoothingEnabled(el.attribute("morphologicalSmoothing") == "1"),
      m_normalizeIllumination(el.attribute("normalizeIlluminationBW") == "1"),
      // Files of ScanTailor Advanced name them after the method that used them first.
      m_lowerBound(boundFromXml(el, "lowerBound", "wolfLowerBound", 1)),
      m_upperBound(boundFromXml(el, "upperBound", "wolfUpperBound", 254)),
      m_coloredDimming(XmlUnmarshaller::numberInRange(el, "coloredDimming", MIN_COLORED_DIMMING, MAX_COLORED_DIMMING)),
      m_colorSegmenterOptions(el.namedItem("color-segmenter-options").toElement()) {
  findMethod(el.attribute("binarizationMethod"), &m_binarizationMethod);  // Unknown names keep Otsu.
  setAllValuesToDefaults();

  QDomElement methodEl = el.firstChildElement("method");
  if (methodEl.isNull()) {
    setValues(m_binarizationMethod, valuesFromAttributes(el, m_binarizationMethod));
  }
  for (; !methodEl.isNull(); methodEl = methodEl.nextSiblingElement("method")) {
    BinarizationMethod method;
    if (findMethod(methodEl.attribute("name"), &method)) {
      setValues(method, valuesFromMethodElement(methodEl, method));
    }
  }
}

void BlackWhiteOptions::setAllValuesToDefaults() {
  for (int i = 0; i < METHOD_COUNT; ++i) {
    m_values[i] = defaultValues(static_cast<BinarizationMethod>(i));
  }
}

QDomElement BlackWhiteOptions::toXml(QDomDocument& doc, const QString& name) const {
  QDomElement el(doc.createElement(name));
  el.setAttribute("savitzkyGolaySmoothing", m_savitzkyGolaySmoothingEnabled ? "1" : "0");
  el.setAttribute("morphologicalSmoothing", m_morphologicalSmoothingEnabled ? "1" : "0");
  el.setAttribute("normalizeIlluminationBW", m_normalizeIllumination ? "1" : "0");
  el.setAttribute("lowerBound", m_lowerBound);
  el.setAttribute("upperBound", m_upperBound);
  if (m_coloredDimming != 0.0) {
    el.setAttribute("coloredDimming", Utils::doubleToString(m_coloredDimming));
  }
  el.setAttribute("binarizationMethod", formatBinarizationMethod(m_binarizationMethod));
  for (int i = 0; i < METHOD_COUNT; ++i) {
    const auto method = static_cast<BinarizationMethod>(i);
    // The method of the page is always written, so that its result doesn't follow a later change of
    // a default. The others only when they differ, as a project has many pages.
    if ((method == m_binarizationMethod) || (m_values[i] != defaultValues(method))) {
      QDomElement methodEl(doc.createElement("method"));
      methodEl.setAttribute("name", formatBinarizationMethod(method));
      methodEl.setAttribute("delta", m_values[i].thresholdAdjustment);
      if (method != T_OTSU) {
        methodEl.setAttribute("coef", Utils::doubleToString(m_values[i].coef));
        methodEl.setAttribute("window", m_values[i].windowSize);
      }
      el.appendChild(methodEl);
    }
  }
  el.appendChild(m_colorSegmenterOptions.toXml(doc, "color-segmenter-options"));
  return el;
}

BlackWhiteOptions::MethodValues BlackWhiteOptions::values(const BinarizationMethod method) const {
  return m_values[method];
}

void BlackWhiteOptions::setValues(const BinarizationMethod method, const MethodValues& values) {
  m_values[method] = values;
}

bool BlackWhiteOptions::MethodValues::operator==(const MethodValues& other) const {
  return (thresholdAdjustment == other.thresholdAdjustment) && (coef == other.coef) && (windowSize == other.windowSize);
}

bool BlackWhiteOptions::operator==(const BlackWhiteOptions& other) const {
  return (m_savitzkyGolaySmoothingEnabled == other.m_savitzkyGolaySmoothingEnabled)
         && (m_morphologicalSmoothingEnabled == other.m_morphologicalSmoothingEnabled)
         && (m_normalizeIllumination == other.m_normalizeIllumination) && (m_values == other.m_values)
         && (m_lowerBound == other.m_lowerBound) && (m_upperBound == other.m_upperBound)
         && (m_coloredDimming == other.m_coloredDimming) && (m_binarizationMethod == other.m_binarizationMethod)
         && (m_colorSegmenterOptions == other.m_colorSegmenterOptions);
}

bool BlackWhiteOptions::findMethod(const QString& name, BinarizationMethod* out) {
  for (const auto& spec : methods) {
    if (spec.name == name) {
      *out = spec.method;
      return true;
    }
  }
  return false;
}

QString BlackWhiteOptions::formatBinarizationMethod(BinarizationMethod method) {
  return static_cast<unsigned>(method) < METHOD_COUNT ? methods[method].name.toString() : QString();
}

namespace {
// Only a damaged or hand-edited file holds a value outside its field. It must not reach the color
// segmenter, which would overflow on it or take a root of a negative number.
int segmenterValue(const QDomElement& el, const char* name, const int min, const int max, const int defaultValue) {
  bool ok = false;
  const int value = el.attribute(name).toInt(&ok);
  return (ok && (value >= min) && (value <= max)) ? value : defaultValue;
}

int thresholdAdjustment(const QDomElement& el, const char* name) {
  return segmenterValue(el, name, -99, 99, 0);
}
}  // namespace

BlackWhiteOptions::ColorSegmenterOptions::ColorSegmenterOptions(const QDomElement& el)
    : m_isEnabled(el.attribute("enabled") == "1"),
      m_noiseReduction(segmenterValue(el, "noiseReduction", 0, 999, 7)),
      m_redThresholdAdjustment(thresholdAdjustment(el, "redThresholdAdjustment")),
      m_greenThresholdAdjustment(thresholdAdjustment(el, "greenThresholdAdjustment")),
      m_blueThresholdAdjustment(thresholdAdjustment(el, "blueThresholdAdjustment")),
      m_posterizeEnabled(el.attribute("posterize") == "1"),
      m_kmeansEnabled(el.attribute("kmeans") == "1"),
      m_kmeansBlackFixed(el.attribute("kmeansBlackFixed", "1") == "1") {
  if (el.hasAttribute("kmeansColors")) {
    m_kmeansColors = std::clamp(el.attribute("kmeansColors").toInt(), MIN_KMEANS_COLORS, MAX_KMEANS_COLORS);
  }
}

QDomElement BlackWhiteOptions::ColorSegmenterOptions::toXml(QDomDocument& doc, const QString& name) const {
  QDomElement el(doc.createElement(name));
  el.setAttribute("enabled", m_isEnabled ? "1" : "0");
  el.setAttribute("noiseReduction", m_noiseReduction);
  el.setAttribute("redThresholdAdjustment", m_redThresholdAdjustment);
  el.setAttribute("greenThresholdAdjustment", m_greenThresholdAdjustment);
  el.setAttribute("blueThresholdAdjustment", m_blueThresholdAdjustment);
  // Always written: without it, a project is from before it was kept apart (see ColorParams).
  el.setAttribute("posterize", m_posterizeEnabled ? "1" : "0");
  // Only when not the default, so that older versions read the same file.
  if (m_kmeansEnabled) {
    el.setAttribute("kmeans", "1");
  }
  if (m_kmeansColors != DEFAULT_KMEANS_COLORS) {
    el.setAttribute("kmeansColors", m_kmeansColors);
  }
  if (!m_kmeansBlackFixed) {
    el.setAttribute("kmeansBlackFixed", "0");
  }
  return el;
}

bool BlackWhiteOptions::ColorSegmenterOptions::operator==(const BlackWhiteOptions::ColorSegmenterOptions& other) const {
  return (m_isEnabled == other.m_isEnabled) && (m_noiseReduction == other.m_noiseReduction)
         && (m_redThresholdAdjustment == other.m_redThresholdAdjustment)
         && (m_greenThresholdAdjustment == other.m_greenThresholdAdjustment)
         && (m_blueThresholdAdjustment == other.m_blueThresholdAdjustment)
         && (m_posterizeEnabled == other.m_posterizeEnabled) && (m_kmeansEnabled == other.m_kmeansEnabled)
         && (m_kmeansColors == other.m_kmeansColors) && (m_kmeansBlackFixed == other.m_kmeansBlackFixed);
}

}  // namespace output
