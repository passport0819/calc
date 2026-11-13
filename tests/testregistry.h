#pragma once

#include <QList>
#include <QObject>
#include <functional>

// Every test file registers its class with CALC_TEST(ClassName); tests/main.cpp
// runs them all, so each module keeps its tests in its own file.
using TestFactory = std::function<QObject *()>;

inline QList<TestFactory> &testRegistry() {
    static QList<TestFactory> registry;
    return registry;
}

inline int registerTest(TestFactory factory) {
    testRegistry().append(std::move(factory));
    return 0;
}

#define CALC_TEST(Class) \
    static const int calcTestRegistered_##Class = registerTest([]() -> QObject * { return new Class; });
