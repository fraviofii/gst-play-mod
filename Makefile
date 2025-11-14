# Makefile for Custom Playbin GStreamer Project

# Project configuration
PROJECT_NAME = gst-play-mod
VERSION = 1.0

# Compiler and flags
CC = gcc
CFLAGS = -Wall -Wextra -std=c99 -g -O2
LDFLAGS = 

# GStreamer packages
GST_PACKAGES = gstreamer-1.0 gstreamer-base-1.0 gstreamer-audio-1.0 gstreamer-video-1.0

# Get GStreamer compile and link flags
GST_CFLAGS = $(shell pkg-config --cflags $(GST_PACKAGES))
GST_LIBS = $(shell pkg-config --libs $(GST_PACKAGES))

# Add GLib flags (required for GObject)
GLIB_CFLAGS = $(shell pkg-config --cflags glib-2.0 gobject-2.0)
GLIB_LIBS = $(shell pkg-config --libs glib-2.0 gobject-2.0)

# Combine all flags
ALL_CFLAGS = $(CFLAGS) $(GST_CFLAGS) $(GLIB_CFLAGS)
ALL_LIBS = $(GST_LIBS) $(GLIB_LIBS) $(LDFLAGS)

# Source files
SOURCES = main.c custom_playbin.c
HEADERS = custom_playbin.h
OBJECTS = $(SOURCES:.c=.o)

# Target executable
TARGET = $(PROJECT_NAME)

# Default target
all: $(TARGET)

# Build the main executable
$(TARGET): $(OBJECTS)
	$(CC) $(OBJECTS) -o $@ $(ALL_LIBS)
	@echo "Build complete: $(TARGET)"

# Compile object files
%.o: %.c $(HEADERS)
	$(CC) $(ALL_CFLAGS) -c $< -o $@

# Clean build artifacts
clean:
	rm -f $(OBJECTS) $(TARGET)
	@echo "Clean complete"

# Install target (optional)
install: $(TARGET)
	install -d $(DESTDIR)/usr/local/bin
	install -m 755 $(TARGET) $(DESTDIR)/usr/local/bin/

# Uninstall target (optional)
uninstall:
	rm -f $(DESTDIR)/usr/local/bin/$(TARGET)

# Check dependencies
check-deps:
	@echo "Checking dependencies..."
	@pkg-config --exists $(GST_PACKAGES) || (echo "Error: GStreamer development packages not found" && exit 1)
	@pkg-config --exists glib-2.0 gobject-2.0 || (echo "Error: GLib development packages not found" && exit 1)
	@echo "All dependencies found"

# Debug build
debug: CFLAGS += -DDEBUG -g3 -O0
debug: $(TARGET)

# Release build
release: CFLAGS += -DNDEBUG -O3
release: clean $(TARGET)

# Run the program (with example arguments)
run: $(TARGET)
	./$(TARGET)

# Show help
help:
	@echo "Available targets:"
	@echo "  all       - Build the project (default)"
	@echo "  clean     - Remove build artifacts"
	@echo "  debug     - Build with debug symbols"
	@echo "  release   - Build optimized release version"
	@echo "  install   - Install to system"
	@echo "  uninstall - Remove from system"
	@echo "  check-deps- Check if dependencies are installed"
	@echo "  run       - Build and run the program"
	@echo "  help      - Show this help message"

# Declare phony targets
.PHONY: all clean install uninstall check-deps debug release run help

# Show build information
info:
	@echo "Project: $(PROJECT_NAME) v$(VERSION)"
	@echo "Compiler: $(CC)"
	@echo "CFLAGS: $(ALL_CFLAGS)"
	@echo "LIBS: $(ALL_LIBS)"
	@echo "Sources: $(SOURCES)"
	@echo "Target: $(TARGET)"