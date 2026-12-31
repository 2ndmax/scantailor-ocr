// EDG in MSVC mode rejects Qt's constant QBasicAtomicInt initializers
// in qmetatype.h (#3115). Use Qt's empty fallback for this analysis only.
#include <QtCore/qcompilerdetection.h>
#undef Q_CONSTINIT
#define Q_CONSTINIT
