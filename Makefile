
CFLAGS_GSTREAMER = $(shell pkg-config --cflags --libs gstreamer-1.0 gstreamer-audio-1.0 gstreamer-video-1.0)

CFLAGS = -g -Wall -Werror -lm

VERSION = 1.0

all: gst-play-mod

gst-play-mod: gst-play-mod.c
	gcc $< -o $@-$(VERSION) $(CFLAGS) $(CFLAGS_GSTREAMER)

clean:
	rm -f gst-play-mod-$(VERSION) *.o


.PHONY: all clean
