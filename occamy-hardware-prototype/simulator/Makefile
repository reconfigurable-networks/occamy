# Packet simulator used for the simulator bars of Fig 5 (bottom). This is the version from
# September 2025 (development commit 100c8ba); it differs from the simulator at the top level of
# this repository, which does not run with congestion control off (--cc-strategy NONE).
# Needs a C++20 compiler, boost (program_options, system, filesystem, iostreams) and oneTBB.
#   make                     # or e.g. make CXX=g++-11, make CPPFLAGS=-I... LDFLAGS=-L...
CXX ?= g++
SRCDIR := src
BUILDDIR := build
TARGET := sim

SOURCES := $(shell find $(SRCDIR) -type f -name '*.cpp')
OBJECTS := $(patsubst $(SRCDIR)/%.cpp,$(BUILDDIR)/%.o,$(SOURCES))

CXXFLAGS ?= -g -O2
override CXXFLAGS += -std=c++20
LDLIBS := -lboost_program_options -lboost_system -lboost_filesystem -ltbb

$(TARGET): $(OBJECTS)
	$(CXX) $^ -o $@ $(LDFLAGS) $(LDLIBS)

$(BUILDDIR)/%.o: $(SRCDIR)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) -c -o $@ $<

clean:
	$(RM) -r $(BUILDDIR) $(TARGET)

.PHONY: clean
