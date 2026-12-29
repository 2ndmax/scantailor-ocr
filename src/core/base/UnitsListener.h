// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_UNITSLISTENER_H_
#define SCANTAILOR_CORE_UNITSLISTENER_H_


#include "Units.h"

class Dpi;

class UnitsListener {
 protected:
  UnitsListener();

 public:
  // UnitsProvider registers this address for the lifetime of the listener.
  UnitsListener(const UnitsListener&) = delete;
  UnitsListener& operator=(const UnitsListener&) = delete;

  virtual ~UnitsListener();

  virtual void onUnitsChanged(Units units) = 0;
};

#endif  // SCANTAILOR_CORE_UNITSLISTENER_H_
