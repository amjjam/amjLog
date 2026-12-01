CXX ?= g++
prefix ?= /usr/local
AMJCOM_PREFIX ?= $(prefix)
COM ?= 0
QT ?= 0
QMAKE ?= qmake6
PKG_CONFIG ?= pkg-config

CPPFLAGS += -Iinclude
CXXFLAGS ?= -O2 -g
override CXXFLAGS += -std=c++17 -Wall -Wextra -Wpedantic -pthread -fPIC

COM_CPPFLAGS = -I$(AMJCOM_PREFIX)/include
COM_LDLIBS = -L$(AMJCOM_PREFIX)/lib -lamjCom
QT_CFLAGS = $(shell $(PKG_CONFIG) --cflags Qt6Widgets)
QT_LIBS = $(shell $(PKG_CONFIG) --libs Qt6Widgets)
MOC ?= $(shell $(QMAKE) -query QT_HOST_LIBEXECS)/moc

# Find companion libraries beside each .so, and amjCom in its installation.
# $$ passes a literal dollar sign through make to the shell.
LIB_RPATH = -Wl,-rpath,'$$ORIGIN' -Wl,-rpath,'$(AMJCOM_PREFIX)/lib'
SHARED_FLAGS = -shared -Wl,-z,defs

# Run tests against this build, preserving any existing runtime search path.
TEST_ENV = LD_LIBRARY_PATH="$(abspath build):$(AMJCOM_PREFIX)/lib$${LD_LIBRARY_PATH:+:$$LD_LIBRARY_PATH}"

LIBS = build/libamjLog.so
HEADERS = include/amjLog.H

# Qt always includes the communication library, even with COM=0 explicitly set.
ifneq ($(filter 1,$(COM) $(QT)),)
LIBS += build/libamjLogCom.so
HEADERS += include/amjLogCom.H
endif
ifeq ($(QT),1)
LIBS += build/libamjQLog.so
HEADERS += include/amjQLog.H
endif

.PHONY: all test test-com test-qt install clean
all: $(LIBS)

build:
	mkdir -p $@

build/amjLog.o: src/amjLog.C include/amjLog.H | build
	$(CXX) $(CPPFLAGS) -Ithird_party/include $(CXXFLAGS) -c $< -o $@

build/amjLogCom.o: src/amjLogCom.C include/amjLogCom.H include/amjLog.H | build
	$(CXX) $(CPPFLAGS) $(COM_CPPFLAGS) $(CXXFLAGS) -c $< -o $@

build/amjQLog.o: src/amjQLog.C include/amjQLog.H include/amjLogCom.H include/amjLog.H | build
	$(CXX) $(CPPFLAGS) $(COM_CPPFLAGS) $(QT_CFLAGS) $(CXXFLAGS) -c $< -o $@

build/moc_amjQLog.C: include/amjQLog.H include/amjLogCom.H include/amjLog.H | build
	$(MOC) $(CPPFLAGS) $(COM_CPPFLAGS) $(QT_CFLAGS) $< -o $@

build/moc_amjQLog.o: build/moc_amjQLog.C
	$(CXX) $(CPPFLAGS) $(COM_CPPFLAGS) $(QT_CFLAGS) $(CXXFLAGS) -c $< -o $@

# Each shared library links its own dependencies.
build/libamjLog.so: build/amjLog.o Makefile
	$(CXX) $(LDFLAGS) $(SHARED_FLAGS) -Wl,-soname,libamjLog.so \
	  -o $@ build/amjLog.o $(LIB_RPATH) -pthread

build/libamjLogCom.so: build/amjLogCom.o build/libamjLog.so Makefile
	$(CXX) $(LDFLAGS) $(SHARED_FLAGS) -Wl,-soname,libamjLogCom.so \
	  -o $@ build/amjLogCom.o -Lbuild -lamjLog $(COM_LDLIBS) \
	  $(LIB_RPATH) -pthread

build/libamjQLog.so: build/amjQLog.o build/moc_amjQLog.o build/libamjLogCom.so build/libamjLog.so Makefile
	$(CXX) $(LDFLAGS) $(SHARED_FLAGS) -Wl,-soname,libamjQLog.so \
	  -o $@ build/amjQLog.o build/moc_amjQLog.o \
	  -Lbuild -lamjLogCom -lamjLog $(COM_LDLIBS) $(QT_LIBS) \
	  $(LIB_RPATH) -pthread

build/test_core: tests/test_core.C build/libamjLog.so
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(LDFLAGS) $< -Lbuild -lamjLog -o $@
test: build/test_core
	$(TEST_ENV) ./build/test_core

build/test_com: tests/test_com.C build/libamjLogCom.so build/libamjLog.so
	$(CXX) $(CPPFLAGS) $(COM_CPPFLAGS) $(CXXFLAGS) $(LDFLAGS) $< \
	  -Lbuild -lamjLogCom -lamjLog $(COM_LDLIBS) -o $@
test-com: build/test_com
	$(TEST_ENV) ./build/test_com

build/test_qt: tests/test_qt.C build/libamjQLog.so build/libamjLogCom.so build/libamjLog.so
	$(CXX) $(CPPFLAGS) $(COM_CPPFLAGS) $(QT_CFLAGS) $(CXXFLAGS) $(LDFLAGS) $< \
	  -Lbuild -lamjQLog -lamjLogCom -lamjLog $(COM_LDLIBS) $(QT_LIBS) -o $@
test-qt: build/test_qt
	$(TEST_ENV) QT_QPA_PLATFORM=offscreen ./build/test_qt

install: all
	install -d $(DESTDIR)$(prefix)/include $(DESTDIR)$(prefix)/lib
	install -m 644 $(HEADERS) $(DESTDIR)$(prefix)/include/
	install -m 755 $(LIBS) $(DESTDIR)$(prefix)/lib/

clean:
	rm -rf build
