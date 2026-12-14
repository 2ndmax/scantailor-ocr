// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <BinaryImage.h>
#include <GrayImage.h>

#include <QDomDocument>
#include <QImage>
#include <QSize>
#include <array>
#include <boost/test/unit_test.hpp>
#include <cstdint>

#include "filters/output/BlackWhiteBinarization.h"
#include "filters/output/BlackWhiteOptions.h"
#include "filters/output/Filter.h"

using namespace imageproc;

namespace output {
namespace tests {

BOOST_AUTO_TEST_SUITE(BlackWhiteBinarizationTestSuite)

namespace {
// Lines of dark blocks on paper that gets darker towards the right.
QImage makeTextPage() {
  GrayImage image(QSize(131, 97));
  for (int y = 0; y < image.height(); ++y) {
    uint8_t* line = image.data() + y * image.stride();
    for (int x = 0; x < image.width(); ++x) {
      const bool inTextLine = (y % 16) >= 4 && (y % 16) < 12;
      const bool inLetter = (x % 9) < 6 && ((x / 9 + y / 16) % 5) != 0;
      line[x] = static_cast<uint8_t>((inTextLine && inLetter) ? 30 : 230 - x / 2);
    }
  }
  return image.toQImage();
}

// The whole range of gray values, the same on every machine.
QImage makeNoisePage() {
  GrayImage image(QSize(64, 64));
  for (int y = 0; y < image.height(); ++y) {
    uint8_t* line = image.data() + y * image.stride();
    for (int x = 0; x < image.width(); ++x) {
      line[x] = static_cast<uint8_t>(((x * 7919 + y * 104729) ^ (x * y * 31)) & 255);
    }
  }
  return image.toQImage();
}

// See TestBinarize.cpp for why the expected checksums only hold without fused multiply-add.
#if (defined(_M_X64) || defined(__x86_64__)) && !defined(__FMA__)
constexpr bool kChecksumsApply = true;
#else
constexpr bool kChecksumsApply = false;
#endif

// FNV-1a over the size and the pixels of the images.
class Checksum {
 public:
  void add(const BinaryImage& image) {
    addByte(image.width() & 255);
    addByte(image.height() & 255);
    for (int y = 0; y < image.height(); ++y) {
      for (int x = 0; x < image.width(); ++x) {
        addByte(image.getPixel(x, y) == BLACK ? 1 : 0);
      }
    }
  }

  uint32_t value() const { return m_value; }

 private:
  void addByte(const uint32_t byte) { m_value = (m_value ^ byte) * 16777619u; }

  uint32_t m_value = 2166136261u;
};

struct Bounds {
  int lower;
  int upper;
};

// The default bounds, which most methods leave out, and narrower ones.
const Bounds kBounds[] = {{1, 254}, {110, 150}};

BlackWhiteOptions makeProgrammaticOptions(const BinarizationMethod method, const Bounds& bounds) {
  BlackWhiteOptions options;
  options.setBinarizationMethod(method);
  const bool strengthOfWolf = (method == T_WOLF) || (method == T_FOX) || (method == T_WINDOW) || (method == T_GRAD);
  options.setValues(method, {7, strengthOfWolf ? 0.17 : 0.41, 31});
  options.setLowerBound(bounds.lower);
  options.setUpperBound(bounds.upper);
  return options;
}

struct Expected {
  BinarizationMethod method;
  const char* name;
  double defaultCoef;
  std::array<uint32_t, 2> perBounds;
};

// clang-format off
const Expected kExpected[] = {
    {T_OTSU,       "otsu",       0.34, {0x78E6121F, 0x78E6121F}},
    {T_SAUVOLA,    "sauvola",    0.34, {0xF6FFD737, 0x958F595D}},
    {T_WOLF,       "wolf",       0.30, {0x35A8DCFE, 0x35A8DCFE}},
    {T_FOX,        "fox",        0.30, {0xFADE9E9A, 0xFADE9E9A}},
    {T_WINDOW,     "window",     0.30, {0xBB990AE0, 0x29841C04}},
    {T_BRADLEY,    "bradley",    0.34, {0xE8265BCE, 0x820C697E}},
    {T_GRAD,       "grad",       0.30, {0x3FFAB14A, 0x3FFAB14A}},
    {T_EDGEPLUS,   "edgeplus",   0.34, {0x6F1F93BD, 0x8268CC5D}},
    {T_BLURDIV,    "blurdiv",    0.34, {0x4D337BC2, 0x4D337BC2}},
    {T_EDGEDIV,    "edgediv",    0.34, {0xA009F31C, 0xA009F31C}},
    {T_GATOS,      "gatos",      0.20, {0xA6D42B77, 0x820C697E}},
    {T_NICK,       "nick",       0.10, {0x3F68A2A7, 0x820C697E}},
    {T_SINGH,      "singh",      0.30, {0xCFFCA85C, 0x820C697E}},
    {T_ROBUST,     "robust",     0.20, {0x9147A855, 0x5DF85575}},
    {T_MULTISCALE, "multiscale", 0.20, {0xD0BC37A7, 0xD0BC37A7}},
};
// clang-format on
}  // namespace

BOOST_AUTO_TEST_CASE(method_names_and_defaults_match_the_saved_project_and_cli) {
  static_assert(std::size(kExpected) == BlackWhiteOptions::METHOD_COUNT);
  QDomDocument doc;
  BlackWhiteOptions options;
  for (const auto& entry : kExpected) {
    const QString name = QString::fromLatin1(entry.name);
    BOOST_TEST_CONTEXT(entry.name) {
      options.setBinarizationMethod(entry.method);
      const QDomElement el = options.toXml(doc, "bw");
      BOOST_CHECK(el.attribute("binarizationMethod") == name);
      BOOST_CHECK(BlackWhiteOptions(el).getBinarizationMethod() == entry.method);
      BOOST_CHECK(Filter::formatBinarizationMethodName(entry.method) == name);
      BinarizationMethod parsed = T_OTSU;
      BOOST_REQUIRE(Filter::parseBinarizationMethodName(" " + name.toUpper() + " ", &parsed));
      BOOST_CHECK(parsed == entry.method);
      const bool small = entry.method == T_ROBUST || entry.method == T_MULTISCALE;
      const auto values = options.values();
      BOOST_CHECK_EQUAL(values.windowSize, small ? 40 : 200);
      BOOST_CHECK_EQUAL(values.thresholdAdjustment, 0);
      BOOST_CHECK_EQUAL(values.coef, entry.defaultCoef);
    }
  }
  BinarizationMethod parsed = T_WOLF;
  BOOST_CHECK(!Filter::parseBinarizationMethodName("unknown", &parsed));
  BOOST_CHECK(parsed == T_WOLF);
  QDomElement el = doc.createElement("bw");
  el.setAttribute("binarizationMethod", " WOLF ");
  BOOST_CHECK(BlackWhiteOptions(el).getBinarizationMethod() == T_OTSU);
}

BOOST_AUTO_TEST_CASE(segmenter_preserves_explicit_false_and_distinguishes_missing_from_invalid_colors) {
  using Segmenter = BlackWhiteOptions::ColorSegmenterOptions;
  QDomDocument doc;
  QDomElement el = Segmenter().toXml(doc, "segmenter");
  BOOST_CHECK(el.attribute("posterize") == "0");
  BOOST_CHECK(!el.hasAttribute("kmeansColors"));
  BOOST_CHECK_EQUAL(Segmenter(el).kmeansColors, 6);
  el.setAttribute("kmeansColors", "invalid");
  BOOST_CHECK_EQUAL(Segmenter(el).kmeansColors, 2);
  el.setAttribute("kmeansColors", 99);
  el.setAttribute("kmeansBlackFixed", "0");
  const Segmenter loaded(el);
  BOOST_CHECK_EQUAL(loaded.kmeansColors, 16);
  BOOST_CHECK(!loaded.kmeansBlackFixed);
  BOOST_CHECK(Segmenter(loaded.toXml(doc, "segmenter")) == loaded);
}

// Holds what each method makes of the options, bit by bit.
BOOST_AUTO_TEST_CASE(test_every_method_reads_its_own_settings) {
  const QImage pages[] = {makeTextPage(), makeNoisePage()};

  for (const Expected& expected : kExpected) {
    for (size_t boundsIndex = 0; boundsIndex < expected.perBounds.size(); ++boundsIndex) {
      BOOST_TEST_CONTEXT("method " << static_cast<int>(expected.method) << ", bounds " << boundsIndex) {
        const BlackWhiteOptions options = makeProgrammaticOptions(expected.method, kBounds[boundsIndex]);

        Checksum checksum;
        for (size_t pageIndex = 0; pageIndex < std::size(pages); ++pageIndex) {
          const QImage& page = pages[pageIndex];
          const BinaryImage result = binarizeBlackWhite(page, options);
          BOOST_CHECK_EQUAL(result.size().width(), page.width());
          BOOST_CHECK_EQUAL(result.size().height(), page.height());
          if (pageIndex == 0) {
            const int blackPixels = result.countBlackPixels();
            BOOST_CHECK_GT(blackPixels, 0);
            BOOST_CHECK_LT(blackPixels, result.width() * result.height());
          }
          checksum.add(result);
        }
        if (kChecksumsApply) {
          BOOST_CHECK_EQUAL(checksum.value(), expected.perBounds[boundsIndex]);
        }
      }
    }
  }
}

// A project file of ScanTailor Advanced holds the values as attributes of one element. The page has
// to come out as its method makes it with these values, so the checksums are the ones above.
BOOST_AUTO_TEST_CASE(test_a_file_with_the_values_as_attributes_gives_the_same_result) {
  const QImage pages[] = {makeTextPage(), makeNoisePage()};

  for (const Expected& expected : kExpected) {
    for (size_t boundsIndex = 0; boundsIndex < expected.perBounds.size(); ++boundsIndex) {
      BOOST_TEST_CONTEXT("method " << expected.name << ", bounds " << boundsIndex) {
        QDomDocument doc;
        QDomElement el = doc.createElement(QStringLiteral("bw"));
        el.setAttribute(QStringLiteral("binarizationMethod"), QString::fromLatin1(expected.name));
        el.setAttribute(QStringLiteral("windowSize"), 31);
        el.setAttribute(QStringLiteral("sauvolaCoef"), QStringLiteral("0.41"));
        el.setAttribute(QStringLiteral("wolfCoef"), QStringLiteral("0.17"));
        el.setAttribute(QStringLiteral("thresholdAdj"), 7);
        el.setAttribute(QStringLiteral("wolfLowerBound"), kBounds[boundsIndex].lower);
        el.setAttribute(QStringLiteral("wolfUpperBound"), kBounds[boundsIndex].upper);
        const BlackWhiteOptions options(el);
        const BlackWhiteOptions programmatic = makeProgrammaticOptions(expected.method, kBounds[boundsIndex]);
        BOOST_CHECK(options.getBinarizationMethod() == programmatic.getBinarizationMethod());
        BOOST_CHECK(options.values() == programmatic.values());
        BOOST_CHECK_EQUAL(options.getLowerBound(), programmatic.getLowerBound());
        BOOST_CHECK_EQUAL(options.getUpperBound(), programmatic.getUpperBound());

        Checksum checksum;
        for (const QImage& page : pages) {
          const BinaryImage fromXml = binarizeBlackWhite(page, options);
          const BinaryImage fromProgrammatic = binarizeBlackWhite(page, programmatic);
          BOOST_CHECK(fromXml == fromProgrammatic);
          checksum.add(fromXml);
        }
        if (kChecksumsApply) {
          BOOST_CHECK_EQUAL(checksum.value(), expected.perBounds[boundsIndex]);
        }
      }
    }
  }
}

namespace {
const BlackWhiteOptions::MethodValues kChangedValues{3, 0.27, 120};

int methodElementCount(const QDomElement& el) {
  int count = 0;
  for (QDomElement method = el.firstChildElement(QStringLiteral("method")); !method.isNull();
       method = method.nextSiblingElement(QStringLiteral("method"))) {
    ++count;
  }
  return count;
}
}  // namespace

BOOST_AUTO_TEST_CASE(test_each_method_keeps_its_values_when_another_is_chosen) {
  BlackWhiteOptions options;
  options.setBinarizationMethod(T_GATOS);
  options.setValues(T_GATOS, kChangedValues);

  options.setBinarizationMethod(T_WOLF);
  BOOST_CHECK(options.values() == BlackWhiteOptions::defaultValues(T_WOLF));

  options.setBinarizationMethod(T_GATOS);
  BOOST_CHECK(options.values() == kChangedValues);
}

BOOST_AUTO_TEST_CASE(test_the_values_of_all_methods_survive_the_file) {
  BlackWhiteOptions options;
  options.setBinarizationMethod(T_ROBUST);
  options.setValues(T_GATOS, kChangedValues);
  options.setValues(
      T_OTSU, {5, BlackWhiteOptions::defaultValues(T_OTSU).coef, BlackWhiteOptions::defaultValues(T_OTSU).windowSize});
  options.setLowerBound(11);
  options.setUpperBound(240);

  QDomDocument doc;
  const QDomElement el = options.toXml(doc, QStringLiteral("bw"));

  BOOST_CHECK(BlackWhiteOptions(el) == options);
  // The method of the page and those that differ from their defaults.
  BOOST_CHECK_EQUAL(methodElementCount(el), 3);
}

BOOST_AUTO_TEST_CASE(test_values_in_attributes_count_for_the_method_of_the_page_only) {
  QDomDocument doc;
  QDomElement el = doc.createElement(QStringLiteral("bw"));
  el.setAttribute(QStringLiteral("binarizationMethod"), QStringLiteral("sauvola"));
  el.setAttribute(QStringLiteral("windowSize"), 31);
  el.setAttribute(QStringLiteral("sauvolaCoef"), QStringLiteral("0.41"));
  el.setAttribute(QStringLiteral("wolfCoef"), QStringLiteral("0.17"));
  el.setAttribute(QStringLiteral("thresholdAdj"), 7);
  el.setAttribute(QStringLiteral("wolfLowerBound"), 20);
  el.setAttribute(QStringLiteral("wolfUpperBound"), 200);

  const BlackWhiteOptions options(el);

  BOOST_CHECK(options.values(T_SAUVOLA) == (BlackWhiteOptions::MethodValues{7, 0.41, 31}));
  BOOST_CHECK_EQUAL(options.getLowerBound(), 20);
  BOOST_CHECK_EQUAL(options.getUpperBound(), 200);
  BOOST_CHECK(options.values(T_WOLF) == BlackWhiteOptions::defaultValues(T_WOLF));
  BOOST_CHECK(options.values(T_OTSU) == BlackWhiteOptions::defaultValues(T_OTSU));
}

BOOST_AUTO_TEST_CASE(test_missing_or_invalid_values_give_the_default_of_the_method) {
  QDomDocument doc;
  QDomElement el = doc.createElement(QStringLiteral("bw"));
  el.setAttribute(QStringLiteral("binarizationMethod"), QStringLiteral("robust"));
  BOOST_CHECK(BlackWhiteOptions(el).values() == BlackWhiteOptions::defaultValues(T_ROBUST));

  QDomElement method = doc.createElement(QStringLiteral("method"));
  method.setAttribute(QStringLiteral("name"), QStringLiteral("robust"));
  el.appendChild(method);
  BOOST_CHECK(BlackWhiteOptions(el).values() == BlackWhiteOptions::defaultValues(T_ROBUST));

  method.setAttribute(QStringLiteral("window"), 2);
  method.setAttribute(QStringLiteral("coef"), QStringLiteral("nan"));
  BOOST_CHECK(BlackWhiteOptions(el).values() == BlackWhiteOptions::defaultValues(T_ROBUST));

  method.setAttribute(QStringLiteral("window"), BlackWhiteOptions::MIN_WINDOW_SIZE);
  BOOST_CHECK_EQUAL(BlackWhiteOptions(el).values().windowSize, BlackWhiteOptions::MIN_WINDOW_SIZE);
}

// Far outside the fields: such a delta overflowed "threshold + delta", such a strength did not fit a float.
BOOST_AUTO_TEST_CASE(test_delta_and_strength_far_outside_their_fields_give_the_default) {
  const BlackWhiteOptions::MethodValues defaults = BlackWhiteOptions::defaultValues(T_SAUVOLA);

  QDomDocument doc;
  QDomElement attributes = doc.createElement(QStringLiteral("bw"));
  attributes.setAttribute(QStringLiteral("binarizationMethod"), QStringLiteral("sauvola"));
  attributes.setAttribute(QStringLiteral("thresholdAdj"), 2147483647);
  attributes.setAttribute(QStringLiteral("sauvolaCoef"), QStringLiteral("1e300"));
  BOOST_CHECK(BlackWhiteOptions(attributes).values(T_SAUVOLA) == defaults);

  QDomElement el = doc.createElement(QStringLiteral("bw"));
  QDomElement method = doc.createElement(QStringLiteral("method"));
  method.setAttribute(QStringLiteral("name"), QStringLiteral("sauvola"));
  method.setAttribute(QStringLiteral("delta"), -2147483647);
  method.setAttribute(QStringLiteral("coef"), QStringLiteral("-1e300"));
  el.appendChild(method);
  BOOST_CHECK(BlackWhiteOptions(el).values(T_SAUVOLA) == defaults);

  method.setAttribute(QStringLiteral("delta"), 100);
  method.setAttribute(QStringLiteral("coef"), QStringLiteral("9.99"));
  BOOST_CHECK_EQUAL(BlackWhiteOptions(el).values(T_SAUVOLA).thresholdAdjustment, 100);
  BOOST_CHECK_EQUAL(BlackWhiteOptions(el).values(T_SAUVOLA).coef, 9.99);
}

BOOST_AUTO_TEST_CASE(test_an_unknown_method_name_changes_nothing) {
  QDomDocument doc;
  QDomElement el = doc.createElement(QStringLiteral("bw"));
  QDomElement method = doc.createElement(QStringLiteral("method"));
  method.setAttribute(QStringLiteral("name"), QStringLiteral("no such method"));
  method.setAttribute(QStringLiteral("delta"), 9);
  el.appendChild(method);

  BOOST_CHECK(BlackWhiteOptions(el).values(T_OTSU) == BlackWhiteOptions::defaultValues(T_OTSU));
}

BOOST_AUTO_TEST_CASE(test_color_segmenter_values_outside_their_fields_give_the_default) {
  using SegmenterOptions = BlackWhiteOptions::ColorSegmenterOptions;
  QDomDocument doc;
  for (const QString& noiseReduction : {QStringLiteral("-1"), QStringLiteral("1000"), QStringLiteral("2147483647")}) {
    QDomElement el = doc.createElement(QStringLiteral("segmenter"));
    el.setAttribute(QStringLiteral("noiseReduction"), noiseReduction);
    BOOST_CHECK_EQUAL(SegmenterOptions(el).noiseReduction, SegmenterOptions().noiseReduction);
  }
  for (const QString& adjustment : {QStringLiteral("-100"), QStringLiteral("100"), QStringLiteral("2147483647")}) {
    QDomElement el = doc.createElement(QStringLiteral("segmenter"));
    el.setAttribute(QStringLiteral("redThresholdAdjustment"), adjustment);
    el.setAttribute(QStringLiteral("greenThresholdAdjustment"), adjustment);
    el.setAttribute(QStringLiteral("blueThresholdAdjustment"), adjustment);
    const SegmenterOptions options(el);
    BOOST_CHECK_EQUAL(options.redThresholdAdjustment, 0);
    BOOST_CHECK_EQUAL(options.greenThresholdAdjustment, 0);
    BOOST_CHECK_EQUAL(options.blueThresholdAdjustment, 0);
  }
}

BOOST_AUTO_TEST_CASE(test_color_segmenter_values_at_the_ends_of_their_fields_are_kept) {
  QDomDocument doc;
  QDomElement el = doc.createElement(QStringLiteral("segmenter"));
  el.setAttribute(QStringLiteral("noiseReduction"), 999);
  el.setAttribute(QStringLiteral("redThresholdAdjustment"), -99);
  el.setAttribute(QStringLiteral("greenThresholdAdjustment"), 99);
  const BlackWhiteOptions::ColorSegmenterOptions options(el);
  BOOST_CHECK_EQUAL(options.noiseReduction, 999);
  BOOST_CHECK_EQUAL(options.redThresholdAdjustment, -99);
  BOOST_CHECK_EQUAL(options.greenThresholdAdjustment, 99);
  el.setAttribute(QStringLiteral("blueThresholdAdjustment"), -99);
  BOOST_CHECK_EQUAL(BlackWhiteOptions::ColorSegmenterOptions(el).blueThresholdAdjustment, -99);
  el.setAttribute(QStringLiteral("noiseReduction"), 0);
  el.setAttribute(QStringLiteral("blueThresholdAdjustment"), 99);
  const BlackWhiteOptions::ColorSegmenterOptions minMax(el);
  BOOST_CHECK_EQUAL(minMax.noiseReduction, 0);
  BOOST_CHECK_EQUAL(minMax.blueThresholdAdjustment, 99);
}

BOOST_AUTO_TEST_CASE(test_color_segmenter_xml_contract_and_equality) {
  using Segmenter = BlackWhiteOptions::ColorSegmenterOptions;
  QDomDocument doc;

  // 1. Default XML writes exactly the first 6 attributes and omits the last 3.
  {
    const Segmenter def;
    const QDomElement el = def.toXml(doc, QStringLiteral("color-segmenter-options"));
    BOOST_CHECK_EQUAL(el.attributes().count(), 6);
    BOOST_CHECK_EQUAL(el.attribute(QStringLiteral("enabled")).toStdString(), "0");
    BOOST_CHECK_EQUAL(el.attribute(QStringLiteral("noiseReduction")).toStdString(), "7");
    BOOST_CHECK_EQUAL(el.attribute(QStringLiteral("redThresholdAdjustment")).toStdString(), "0");
    BOOST_CHECK_EQUAL(el.attribute(QStringLiteral("greenThresholdAdjustment")).toStdString(), "0");
    BOOST_CHECK_EQUAL(el.attribute(QStringLiteral("blueThresholdAdjustment")).toStdString(), "0");
    BOOST_CHECK_EQUAL(el.attribute(QStringLiteral("posterize")).toStdString(), "0");
    BOOST_CHECK(!el.hasAttribute(QStringLiteral("kmeans")));
    BOOST_CHECK(!el.hasAttribute(QStringLiteral("kmeansColors")));
    BOOST_CHECK(!el.hasAttribute(QStringLiteral("kmeansBlackFixed")));
  }

  // 2. Strict boolean parsing ("1" only) and missing kmeansBlackFixed -> true.
  {
    QDomElement missingEl = doc.createElement(QStringLiteral("color-segmenter-options"));
    BOOST_CHECK(Segmenter(missingEl).kmeansBlackFixed);

    for (const char* nonOne : {"0", "", "true", "yes", "2"}) {
      QDomElement el = doc.createElement(QStringLiteral("color-segmenter-options"));
      el.setAttribute(QStringLiteral("enabled"), nonOne);
      el.setAttribute(QStringLiteral("posterize"), nonOne);
      el.setAttribute(QStringLiteral("kmeans"), nonOne);
      el.setAttribute(QStringLiteral("kmeansBlackFixed"), nonOne);
      const Segmenter parsed(el);
      BOOST_CHECK(!parsed.enabled);
      BOOST_CHECK(!parsed.posterize);
      BOOST_CHECK(!parsed.kmeans);
      BOOST_CHECK(!parsed.kmeansBlackFixed);
    }

    QDomElement oneEl = doc.createElement(QStringLiteral("color-segmenter-options"));
    oneEl.setAttribute(QStringLiteral("enabled"), QStringLiteral("1"));
    oneEl.setAttribute(QStringLiteral("posterize"), QStringLiteral("1"));
    oneEl.setAttribute(QStringLiteral("kmeans"), QStringLiteral("1"));
    oneEl.setAttribute(QStringLiteral("kmeansBlackFixed"), QStringLiteral("1"));
    const Segmenter parsedOne(oneEl);
    BOOST_CHECK(parsedOne.enabled);
    BOOST_CHECK(parsedOne.posterize);
    BOOST_CHECK(parsedOne.kmeans);
    BOOST_CHECK(parsedOne.kmeansBlackFixed);
  }

  // 3. kmeansColors: missing -> 6; empty / non-numeric -> toInt() == 0 -> clamped to 2.
  {
    QDomElement el = doc.createElement(QStringLiteral("color-segmenter-options"));
    BOOST_CHECK_EQUAL(Segmenter(el).kmeansColors, 6);
    el.setAttribute(QStringLiteral("kmeansColors"), QStringLiteral(""));
    BOOST_CHECK_EQUAL(Segmenter(el).kmeansColors, 2);
    el.setAttribute(QStringLiteral("kmeansColors"), QStringLiteral("invalid"));
    BOOST_CHECK_EQUAL(Segmenter(el).kmeansColors, 2);
    el.setAttribute(QStringLiteral("kmeansColors"), QStringLiteral("-5"));
    BOOST_CHECK_EQUAL(Segmenter(el).kmeansColors, 2);
    el.setAttribute(QStringLiteral("kmeansColors"), QStringLiteral("2"));
    BOOST_CHECK_EQUAL(Segmenter(el).kmeansColors, 2);
    el.setAttribute(QStringLiteral("kmeansColors"), QStringLiteral("16"));
    BOOST_CHECK_EQUAL(Segmenter(el).kmeansColors, 16);
  }

  // 4. Invalid / empty noiseReduction and RGB adjustments fall back to defaults.
  {
    for (const char* bad : {"", "abc"}) {
      QDomElement el = doc.createElement(QStringLiteral("color-segmenter-options"));
      el.setAttribute(QStringLiteral("noiseReduction"), bad);
      el.setAttribute(QStringLiteral("redThresholdAdjustment"), bad);
      el.setAttribute(QStringLiteral("greenThresholdAdjustment"), bad);
      el.setAttribute(QStringLiteral("blueThresholdAdjustment"), bad);
      const Segmenter parsed(el);
      BOOST_CHECK_EQUAL(parsed.noiseReduction, 7);
      BOOST_CHECK_EQUAL(parsed.redThresholdAdjustment, 0);
      BOOST_CHECK_EQUAL(parsed.greenThresholdAdjustment, 0);
      BOOST_CHECK_EQUAL(parsed.blueThresholdAdjustment, 0);
    }
  }

  // 5. Independent expectation with distinct RGB values and both text flags true simultaneously.
  {
    Segmenter custom;
    custom.enabled = true;
    custom.noiseReduction = 19;
    custom.redThresholdAdjustment = -17;
    custom.greenThresholdAdjustment = 23;
    custom.blueThresholdAdjustment = -41;
    custom.posterize = true;
    custom.kmeans = true;
    custom.kmeansColors = 11;
    custom.kmeansBlackFixed = false;

    const QDomElement el = custom.toXml(doc, QStringLiteral("color-segmenter-options"));
    BOOST_CHECK_EQUAL(el.attributes().count(), 9);
    BOOST_CHECK_EQUAL(el.attribute(QStringLiteral("posterize")).toStdString(), "1");
    BOOST_CHECK_EQUAL(el.attribute(QStringLiteral("kmeans")).toStdString(), "1");
    BOOST_CHECK_EQUAL(el.attribute(QStringLiteral("kmeansColors")).toStdString(), "11");
    BOOST_CHECK_EQUAL(el.attribute(QStringLiteral("kmeansBlackFixed")).toStdString(), "0");

    const Segmenter roundtrip(el);
    BOOST_CHECK(roundtrip == custom);
    BOOST_CHECK_EQUAL(roundtrip.enabled, true);
    BOOST_CHECK_EQUAL(roundtrip.noiseReduction, 19);
    BOOST_CHECK_EQUAL(roundtrip.redThresholdAdjustment, -17);
    BOOST_CHECK_EQUAL(roundtrip.greenThresholdAdjustment, 23);
    BOOST_CHECK_EQUAL(roundtrip.blueThresholdAdjustment, -41);
    BOOST_CHECK_EQUAL(roundtrip.posterize, true);
    BOOST_CHECK_EQUAL(roundtrip.kmeans, true);
    BOOST_CHECK_EQUAL(roundtrip.kmeansColors, 11);
    BOOST_CHECK_EQUAL(roundtrip.kmeansBlackFixed, false);
  }

  // 6. Equality compares all 9 fields even when enabled is false.
  {
    const Segmenter base;
    auto checkDiffers = [&](const auto& mutate) {
      Segmenter modified = base;
      mutate(modified);
      BOOST_CHECK(!(base == modified));
      BOOST_CHECK(base != modified);
    };
    checkDiffers([](Segmenter& s) { s.enabled = true; });
    checkDiffers([](Segmenter& s) { s.noiseReduction = 8; });
    checkDiffers([](Segmenter& s) { s.redThresholdAdjustment = -1; });
    checkDiffers([](Segmenter& s) { s.greenThresholdAdjustment = 2; });
    checkDiffers([](Segmenter& s) { s.blueThresholdAdjustment = -3; });
    checkDiffers([](Segmenter& s) { s.posterize = true; });
    checkDiffers([](Segmenter& s) { s.kmeans = true; });
    checkDiffers([](Segmenter& s) { s.kmeansColors = 7; });
    checkDiffers([](Segmenter& s) { s.kmeansBlackFixed = false; });
  }
}

BOOST_AUTO_TEST_CASE(test_otsu_uses_mask_so_masked_dark_border_does_not_skew_threshold) {
  GrayImage image(QSize(120, 120));
  image.fill(220);
  for (int y = 20; y < 50; ++y) {
    uint8_t* line = image.data() + y * image.stride();
    for (int x = 20; x < 100; ++x) {
      line[x] = 120;
    }
  }
  // Dark area outside the active mask that pulls unmasked Otsu below 120.
  for (int y = 70; y < 120; ++y) {
    uint8_t* line = image.data() + y * image.stride();
    for (int x = 0; x < 120; ++x) {
      line[x] = 0;
    }
  }

  BlackWhiteOptions options;
  options.setBinarizationMethod(T_OTSU);

  const BinaryImage unmasked = binarizeBlackWhite(image.toQImage(), options);
  BOOST_CHECK_EQUAL(unmasked.getPixel(50, 35), WHITE);

  BinaryImage mask(QSize(120, 120), BLACK);
  mask.fill(QRect(0, 70, 120, 50), WHITE);
  const BinaryImage masked = binarizeBlackWhite(image.toQImage(), options, &mask);
  BOOST_CHECK_EQUAL(masked.getPixel(50, 35), BLACK);
  BOOST_CHECK_EQUAL(masked.getPixel(10, 10), WHITE);
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace tests
}  // namespace output
