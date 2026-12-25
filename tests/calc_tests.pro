QT += core gui qml quick quickcontrols2 network testlib dbus
CONFIG += c++17 testcase
# As in calc.pro, so the tests run what is shipped.
CONFIG += qtquickcompiler
QMLCACHE_FLAGS += --only-bytecode
TARGET = calc_tests
TEMPLATE = app

INCLUDEPATH += ../src
LIBS += -lmpfr -lgmp
# libqalculate (GPL-2.0-or-later) is linked in for the Standard notepad, so a
# calc package that is passed on comes under the GPL; calc's own code stays MIT.
CONFIG += link_pkgconfig
PKGCONFIG += libqalculate libsecret-1
RESOURCES += ../src/resources.qrc

# Every source except the app's main(), and every test_*.cpp beside this file.
APP_SOURCES = $$files(../src/*.cpp)
APP_SOURCES -= ../src/main.cpp
SOURCES += main.cpp $$APP_SOURCES $$files(test_*.cpp)
HEADERS += testregistry.h uiwindow.h accessiblewindow.h $$files(../src/*.h)
DEFINES += CALC_SOURCE_DIR=\\\"$$clean_path($$PWD/..)\\\"
