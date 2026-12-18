CC := g++
SRCDIR := src
BUILDDIR := build
TARGET := sim
 
SRCEXT := cpp
SOURCES := $(shell find $(SRCDIR) -type f -name *.$(SRCEXT))
OBJECTS := $(patsubst $(SRCDIR)/%,$(BUILDDIR)/%,$(SOURCES:.$(SRCEXT)=.o))
CFLAGS := -g -std=c++20 # -Wall
LIB := -L /usr/local/lib -L "$(CONDA_PREFIX)/lib" -lboost_program_options -lboost_system -lboost_filesystem -ltbb 
# /opt/homebrew/Cellar/boost/1.86.0_1/lib -L /opt/homebrew/Cellar/tbb/2021.13.0/lib 
INC := -I include -I "$(CONDA_PREFIX)/include"
# LIB := -L /usr/local/lib -lboost_program_options -lboost_system -lboost_filesystem -ltbb
# INC := -I include

$(TARGET): $(OBJECTS)
	@echo " $(CC) $^ -o $(TARGET) $(LIB)"; $(CC) $^ -o $(TARGET) $(LIB)

$(BUILDDIR)/%.o: $(SRCDIR)/%.$(SRCEXT)
	@mkdir -p $(dir $@)
	@echo " $(CC) $(CFLAGS) $(INC) -c -o $@ $<"; $(CC) $(CFLAGS) $(INC) -c -o $@ $<

clean:
	@echo " $(RM) -r $(BUILDDIR) $(TARGET)"; $(RM) -r $(BUILDDIR) $(TARGET)

.PHONY: clean
