#ifndef CUSTOM_PLAYBIN_H
#define CUSTOM_PLAYBIN_H

#include <gst/gst.h>
#include <gst/video/colorbalance.h>

G_BEGIN_DECLS

#define CUSTOM_TYPE_PLAYBIN (custom_playbin_get_type())
G_DECLARE_FINAL_TYPE (CustomPlaybin, custom_playbin, CUSTOM, PLAYBIN, GstBin)

struct _CustomPlaybin {
  GstBin parent;
  
  /* Internal elements */
  GstElement *rtspsrc;         /* RTSP source element */
  GstElement *playsink;        /* Audio/Video sink */
  GstElement *audio_sink;      /* Custom audio sink */
  GstElement *video_sink;      /* Custom video sink */
  
  /* Dynamic decoder elements */
  GstElement *video_decoder;   /* Video decoder pipeline */
  GstElement *audio_decoder;   /* Audio decoder pipeline */
  
  /* Properties */
  gchar *uri;
  gchar *current_uri;
  gchar *next_uri;
  gdouble volume;
  gboolean mute;
  
  /* State */
  gboolean gapless_enabled;
};

CustomPlaybin *custom_playbin_new (void);
void custom_playbin_set_uri (CustomPlaybin *playbin, const gchar *uri);

G_END_DECLS

#endif