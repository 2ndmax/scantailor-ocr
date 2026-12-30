set(sources
    Constants.h
    NonCopyable.h
    FieldSchema.h
    IntrusiveList.h
    FastQueue.h
    ScopedIncDec.h
    Span.h FlagOps.h
    AutoRemovingFile.cpp AutoRemovingFile.h
    Proximity.cpp Proximity.h
    Property.h
    PropertyFactory.cpp PropertyFactory.h
    PropertySet.cpp PropertySet.h
    ThreadBudget.cpp ThreadBudget.h
    SystemMemory.cpp SystemMemory.h
    GridLineTraverser.cpp GridLineTraverser.h
    LineIntersectionScalar.cpp LineIntersectionScalar.h
    XmlMarshaller.cpp XmlMarshaller.h
    XmlUnmarshaller.cpp XmlUnmarshaller.h
    TaskStatus.h
    VecNT.h
    VecT.h
    MatMNT.h
    MatT.h
    PriorityQueue.h
    Grid.h
    Utils.cpp Utils.h)

add_library(foundation STATIC ${sources})
target_link_libraries(foundation PUBLIC Qt::Core Qt::Xml Qt::Gui)
target_include_directories(foundation PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

if (BUILD_TESTS)
  add_subdirectory(tests)
endif()
