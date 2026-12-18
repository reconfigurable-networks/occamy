CXX ?= g++
SRCDIR := src
BUILDDIR := build
TARGET := sim

SOURCES := $(shell find $(SRCDIR) -type f -name '*.cpp')
OBJECTS := $(patsubst $(SRCDIR)/%.cpp,$(BUILDDIR)/%.o,$(SOURCES))

CXXFLAGS ?= -g
CXXFLAGS += -std=c++20
LDLIBS := -lboost_program_options -lboost_system -lboost_filesystem -ltbb

# Extra search paths for boost and tbb, e.g.
#   make CPPFLAGS=-I/opt/homebrew/include LDFLAGS=-L/opt/homebrew/lib
# If a conda environment is active, its include and lib directories are used.
ifneq ($(CONDA_PREFIX),)
CPPFLAGS += -I"$(CONDA_PREFIX)/include"
LDFLAGS += -L"$(CONDA_PREFIX)/lib"
endif

$(TARGET): $(OBJECTS)
	$(CXX) $^ -o $@ $(LDFLAGS) $(LDLIBS)

$(BUILDDIR)/%.o: $(SRCDIR)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) -c -o $@ $<

clean:
	$(RM) -r $(BUILDDIR) $(TARGET)

.PHONY: clean
