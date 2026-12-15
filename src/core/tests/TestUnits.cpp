// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <DefaultParams.h>
#include <DefaultParamsProvider.h>
#include <Dpi.h>
#include <Margins.h>
#include <Units.h>
#include <UnitsConverter.h>
#include <UnitsListener.h>
#include <UnitsProvider.h>

#include <QString>
#include <boost/test/unit_test.hpp>
#include <memory>
#include <set>

BOOST_AUTO_TEST_SUITE(CoreUnitsTestSuite)

BOOST_AUTO_TEST_CASE(test_units_to_string) {
  BOOST_CHECK(unitsToString(PIXELS) == "px");
  BOOST_CHECK(unitsToString(MILLIMETRES) == "mm");
  BOOST_CHECK(unitsToString(CENTIMETRES) == "cm");
  BOOST_CHECK(unitsToString(INCHES) == "in");
}

BOOST_AUTO_TEST_CASE(test_units_from_string) {
  BOOST_CHECK(unitsFromString("px") == PIXELS);
  BOOST_CHECK(unitsFromString("mm") == MILLIMETRES);
  BOOST_CHECK(unitsFromString("cm") == CENTIMETRES);
  BOOST_CHECK(unitsFromString("in") == INCHES);
}

BOOST_AUTO_TEST_CASE(test_units_from_string_defaults_to_mm) {
  BOOST_CHECK(unitsFromString("") == MILLIMETRES);
  BOOST_CHECK(unitsFromString("unknown") == MILLIMETRES);
}

BOOST_AUTO_TEST_CASE(test_units_to_localized_string) {
  QString px = unitsToLocalizedString(PIXELS);
  QString mm = unitsToLocalizedString(MILLIMETRES);
  QString cm = unitsToLocalizedString(CENTIMETRES);
  QString in = unitsToLocalizedString(INCHES);
  BOOST_CHECK(!px.isEmpty());
  BOOST_CHECK(!mm.isEmpty());
  BOOST_CHECK(!cm.isEmpty());
  BOOST_CHECK(!in.isEmpty());
  BOOST_CHECK_EQUAL((std::set<QString>{px, mm, cm, in}).size(), 4u);
}

// Millimetres, centimetres and inches convert without a resolution; only pixels need one.
BOOST_AUTO_TEST_CASE(test_physical_units_convert_without_dpi) {
  const UnitsConverter converter{Dpi()};
  double x = 25.4;
  double y = 50.8;
  converter.convert(x, y, MILLIMETRES, INCHES);
  BOOST_CHECK_CLOSE(x, 1.0, 1e-9);
  BOOST_CHECK_CLOSE(y, 2.0, 1e-9);
  converter.convert(x, y, INCHES, CENTIMETRES);
  BOOST_CHECK_CLOSE(x, 2.54, 1e-9);
  BOOST_CHECK_CLOSE(y, 5.08, 1e-9);

  double px = 100.0;
  double py = 100.0;
  converter.convert(px, py, PIXELS, MILLIMETRES);
  BOOST_CHECK_EQUAL(px, 100.0);  // Left as it is.
}

// Pixels to millimetres and to inches must agree: 72 dpi is 2834.65 pixels per metre, not 2835.
BOOST_AUTO_TEST_CASE(test_pixel_conversion_is_exact) {
  const UnitsConverter converter{Dpi(72, 72)};
  double x = 1000.0;
  double y = 1000.0;
  converter.convert(x, y, PIXELS, MILLIMETRES);
  BOOST_CHECK_CLOSE(x, 1000.0 / 72.0 * 25.4, 1e-9);
  BOOST_CHECK_CLOSE(y, 1000.0 / 72.0 * 25.4, 1e-9);
  converter.convert(x, y, MILLIMETRES, PIXELS);
  BOOST_CHECK_CLOSE(x, 1000.0, 1e-9);

  x = 1000.0;
  converter.convert(x, y, PIXELS, CENTIMETRES);
  BOOST_CHECK_CLOSE(x, 1000.0 / 72.0 * 2.54, 1e-9);
  converter.convert(x, y, CENTIMETRES, PIXELS);
  BOOST_CHECK_CLOSE(x, 1000.0, 1e-9);
}

namespace {
class UnitsGuard {
 public:
  UnitsGuard() : m_provider(UnitsProvider::getInstance()), m_original(m_provider.getUnits()) {}
  ~UnitsGuard() { m_provider.setUnits(m_original); }
  UnitsGuard(const UnitsGuard&) = delete;
  UnitsGuard& operator=(const UnitsGuard&) = delete;

  Units original() const { return m_original; }

 private:
  UnitsProvider& m_provider;
  Units m_original;
};

// Takes itself off the listener list when the units change, as a widget being destroyed in the handler would.
class SelfDeletingListener : public UnitsListener {
 public:
  SelfDeletingListener(int& calls, std::unique_ptr<SelfDeletingListener>& owner) : m_calls(calls), m_owner(owner) {}
  void onUnitsChanged(Units /*units*/) override {
    ++m_calls;
    m_owner.reset();
  }

 private:
  int& m_calls;
  std::unique_ptr<SelfDeletingListener>& m_owner;
};

class CountingListener : public UnitsListener {
 public:
  explicit CountingListener(int& calls) : m_calls(calls) {}
  void onUnitsChanged(Units /*units*/) override { ++m_calls; }

 private:
  int& m_calls;
};
}  // namespace

BOOST_AUTO_TEST_CASE(test_listener_may_remove_itself_while_notified) {
  const UnitsGuard guard;
  UnitsProvider& provider = UnitsProvider::getInstance();
  const Units original = guard.original();
  int calls[3] = {0, 0, 0};
  CountingListener first(calls[0]);
  std::unique_ptr<SelfDeletingListener> selfDeleting;
  selfDeleting = std::make_unique<SelfDeletingListener>(calls[1], selfDeleting);
  CountingListener last(calls[2]);

  provider.setUnits(original == INCHES ? MILLIMETRES : INCHES);
  BOOST_CHECK(!selfDeleting);
  BOOST_CHECK_EQUAL(calls[0], 1);
  BOOST_CHECK_EQUAL(calls[1], 1);
  BOOST_CHECK_EQUAL(calls[2], 1);

  // The deleted listener is gone for good.
  provider.setUnits(original);
  BOOST_CHECK_EQUAL(calls[0], 2);
  BOOST_CHECK_EQUAL(calls[1], 1);
  BOOST_CHECK_EQUAL(calls[2], 2);
}

BOOST_AUTO_TEST_CASE(test_profile_units_follow_the_program_unless_pixels_are_involved) {
  BOOST_CHECK(DefaultParams::displayUnits(MILLIMETRES, INCHES) == INCHES);
  BOOST_CHECK(DefaultParams::displayUnits(MILLIMETRES, CENTIMETRES) == CENTIMETRES);
  BOOST_CHECK(DefaultParams::displayUnits(INCHES, MILLIMETRES) == MILLIMETRES);
  BOOST_CHECK(DefaultParams::displayUnits(MILLIMETRES, PIXELS) == MILLIMETRES);
  BOOST_CHECK(DefaultParams::displayUnits(PIXELS, INCHES) == PIXELS);
}

// A profile shown in another unit keeps its lengths: 25.4 mm are one inch, not 25.4 inches.
BOOST_AUTO_TEST_CASE(test_profile_lengths_are_converted_with_their_unit) {
  DefaultParams profile;
  DefaultParams::SelectContentParams selectContent(profile.getSelectContentParams());
  selectContent.setPageRectSize(QSizeF(254, 508));
  profile.setSelectContentParams(selectContent);
  DefaultParams::PageLayoutParams pageLayout(profile.getPageLayoutParams());
  pageLayout.setHardMargins(Margins(25.4, 50.8, 76.2, 101.6));
  page_layout::OutputSizeOptions outputSize(pageLayout.getOutputSizeOptions());
  outputSize.setTargetSizeMM(QSizeF(127, 254));
  pageLayout.setOutputSizeOptions(outputSize);
  profile.setPageLayoutParams(pageLayout);

  const DefaultParams inches = profile.inUnits(INCHES);

  BOOST_CHECK(inches.getUnits() == INCHES);
  BOOST_CHECK_CLOSE(inches.getSelectContentParams().getPageRectSize().width(), 10.0, 1e-9);
  BOOST_CHECK_CLOSE(inches.getSelectContentParams().getPageRectSize().height(), 20.0, 1e-9);
  const Margins& margins = inches.getPageLayoutParams().getHardMargins();
  BOOST_CHECK_CLOSE(margins.left(), 1.0, 1e-9);
  BOOST_CHECK_CLOSE(margins.top(), 2.0, 1e-9);
  BOOST_CHECK_CLOSE(margins.right(), 3.0, 1e-9);
  BOOST_CHECK_CLOSE(margins.bottom(), 4.0, 1e-9);
  const QSizeF target = inches.getPageLayoutParams().getOutputSizeOptions().targetSizeMM();
  BOOST_CHECK_CLOSE(target.width(), 5.0, 1e-9);
  BOOST_CHECK_CLOSE(target.height(), 10.0, 1e-9);
  // The profile itself is unchanged.
  BOOST_CHECK(profile.getUnits() == MILLIMETRES);
  BOOST_CHECK_CLOSE(profile.getPageLayoutParams().getHardMargins().left(), 25.4, 1e-9);
}

BOOST_AUTO_TEST_CASE(test_profile_units_matrix_pixels_copy_and_set_units) {
  // Full displayUnits matrix.
  for (const Units prog : {PIXELS, MILLIMETRES, CENTIMETRES, INCHES}) {
    BOOST_CHECK(DefaultParams::displayUnits(PIXELS, prog) == PIXELS);
    BOOST_CHECK(DefaultParams::displayUnits(prog, PIXELS) == prog);
  }
  BOOST_CHECK(DefaultParams::displayUnits(CENTIMETRES, INCHES) == INCHES);
  BOOST_CHECK(DefaultParams::displayUnits(INCHES, CENTIMETRES) == CENTIMETRES);

  // Asymmetric, non-integer measurements converted mm -> cm -> in -> mm and mm -> in -> cm -> mm.
  DefaultParams mm;
  DefaultParams::SelectContentParams sc;
  sc.setPageRectSize(QSizeF(148.5, 210.25));
  sc.setPageDetectionBox(QSizeF(125.75, 192.125));
  mm.setSelectContentParams(sc);
  DefaultParams::PageLayoutParams pl;
  pl.setHardMargins(Margins(11.25, 7.5, 14.75, 9.125));
  page_layout::OutputSizeOptions oso;
  oso.setOwnTargetSize(true);
  oso.setTargetSizeMM(QSizeF(140.25, 216.75));
  pl.setOutputSizeOptions(oso);
  mm.setPageLayoutParams(pl);

  const DefaultParams round1 = mm.inUnits(CENTIMETRES).inUnits(INCHES).inUnits(MILLIMETRES);
  const DefaultParams round2 = mm.inUnits(INCHES).inUnits(CENTIMETRES).inUnits(MILLIMETRES);
  for (const DefaultParams* r : {&round1, &round2}) {
    BOOST_CHECK(r->getUnits() == MILLIMETRES);
    BOOST_CHECK_CLOSE(r->getSelectContentParams().getPageRectSize().width(), 148.5, 1e-7);
    BOOST_CHECK_CLOSE(r->getSelectContentParams().getPageRectSize().height(), 210.25, 1e-7);
    BOOST_CHECK_CLOSE(r->getSelectContentParams().getPageDetectionBox().width(), 125.75, 1e-7);
    BOOST_CHECK_CLOSE(r->getSelectContentParams().getPageDetectionBox().height(), 192.125, 1e-7);
    BOOST_CHECK_CLOSE(r->getPageLayoutParams().getHardMargins().left(), 11.25, 1e-7);
    BOOST_CHECK_CLOSE(r->getPageLayoutParams().getHardMargins().top(), 7.5, 1e-7);
    BOOST_CHECK_CLOSE(r->getPageLayoutParams().getHardMargins().right(), 14.75, 1e-7);
    BOOST_CHECK_CLOSE(r->getPageLayoutParams().getHardMargins().bottom(), 9.125, 1e-7);
    BOOST_CHECK_CLOSE(r->getPageLayoutParams().getOutputSizeOptions().targetSizeMM().width(), 140.25, 1e-7);
    BOOST_CHECK_CLOSE(r->getPageLayoutParams().getOutputSizeOptions().targetSizeMM().height(), 216.75, 1e-7);
  }

  // PIXELS conversions in both directions keep existing units and lengths (no implicit DPI).
  const DefaultParams mmToPx = mm.inUnits(PIXELS);
  BOOST_CHECK(mmToPx.getUnits() == MILLIMETRES);
  BOOST_CHECK_CLOSE(mmToPx.getPageLayoutParams().getHardMargins().left(), 11.25, 1e-9);
  BOOST_CHECK_CLOSE(mmToPx.getSelectContentParams().getPageDetectionBox().width(), 125.75, 1e-9);

  DefaultParams px = mm;
  px.setUnits(PIXELS);
  // setUnits only changes the unit tag; it must NOT convert lengths.
  BOOST_CHECK(px.getUnits() == PIXELS);
  BOOST_CHECK_CLOSE(px.getPageLayoutParams().getHardMargins().left(), 11.25, 1e-9);
  BOOST_CHECK_CLOSE(px.getSelectContentParams().getPageRectSize().width(), 148.5, 1e-9);
  const DefaultParams pxToIn = px.inUnits(INCHES);
  BOOST_CHECK(pxToIn.getUnits() == PIXELS);
  BOOST_CHECK_CLOSE(pxToIn.getPageLayoutParams().getHardMargins().left(), 11.25, 1e-9);
  const DefaultParams pxToPx = px.inUnits(PIXELS);
  BOOST_CHECK(pxToPx.getUnits() == PIXELS);
  BOOST_CHECK_CLOSE(pxToPx.getPageLayoutParams().getHardMargins().left(), 11.25, 1e-9);

  // Copy semantics: mutating a copy of DefaultParams or provider's copy never changes source.
  DefaultParams copy = mm;
  DefaultParams::PageLayoutParams copyPl = copy.getPageLayoutParams();
  copyPl.setHardMargins(Margins(1, 2, 3, 4));
  copy.setPageLayoutParams(copyPl);
  BOOST_CHECK_CLOSE(mm.getPageLayoutParams().getHardMargins().left(), 11.25, 1e-9);

  DefaultParams providerCopy = DefaultParamsProvider::getInstance().getParams();
  const double origProviderLeft = providerCopy.getPageLayoutParams().getHardMargins().left();
  DefaultParams::PageLayoutParams modPl = providerCopy.getPageLayoutParams();
  modPl.setHardMargins(Margins(origProviderLeft + 9.0, 1.0, 2.0, 3.0));
  providerCopy.setPageLayoutParams(modPl);
  BOOST_CHECK_CLOSE(DefaultParamsProvider::getInstance().getParams().getPageLayoutParams().getHardMargins().left(),
                    origProviderLeft, 1e-9);
}

BOOST_AUTO_TEST_SUITE_END()
