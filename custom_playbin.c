#include "custom_playbin.h"
#include <gst/audio/streamvolume.h>

/* Forward declarations */
static void on_pad_added (GstElement *element, GstPad *pad, CustomPlaybin *self);
static void on_about_to_finish (GstElement *element, CustomPlaybin *self);
static void on_rtspsrc_error (GstElement *element, GError *error, gchar *debug, CustomPlaybin *self);
static void custom_playbin_get_property (GObject *object, guint prop_id,
                                        GValue *value, GParamSpec *pspec);
static void custom_playbin_set_property (GObject *object, guint prop_id,
                                        const GValue *value, GParamSpec *pspec);
static void custom_playbin_class_init (CustomPlaybinClass *klass);
static void custom_playbin_init (CustomPlaybin *self);
static const GList *custom_playbin_colorbalance_list_channels (GstColorBalance *balance);
static void custom_playbin_colorbalance_set_value (GstColorBalance *balance,
                                                  GstColorBalanceChannel *channel,
                                                  gint value);
static gint custom_playbin_colorbalance_get_value (GstColorBalance *balance,
                                                  GstColorBalanceChannel *channel);
static void custom_playbin_colorbalance_init (GstColorBalanceInterface *iface);

/* Decoder bin creation functions */
static GstElement *create_h264_decoder_bin (CustomPlaybin *self);
static GstElement *create_h265_decoder_bin (CustomPlaybin *self);
static GstElement *create_audio_decoder_bin (CustomPlaybin *self, const gchar *encoding_name);

enum {
  PROP_0,
  PROP_URI,
  PROP_VOLUME,
  PROP_MUTE,
  PROP_AUDIO_SINK,
  PROP_VIDEO_SINK
};

enum {
  SIGNAL_ABOUT_TO_FINISH,
  LAST_SIGNAL
};

static guint custom_playbin_signals[LAST_SIGNAL] = { 0 };

/* Type definition moved to bottom with interface implementation */

static void
custom_playbin_init (CustomPlaybin *self)
{
  /* Create internal elements for RTSP streaming */
  self->rtspsrc = gst_element_factory_make ("rtspsrc", "rtsp-source");
  self->playsink = gst_element_factory_make ("playsink", "sink");
  
  if (!self->rtspsrc || !self->playsink) {
    GST_ERROR ("Failed to create internal elements");
    return;
  }
  
  /* Configure RTSP source with optimized settings for packet loss/reordering */
  g_object_set (self->rtspsrc,
                "latency", 400,                     /* Balanced latency for reordering (400ms) */
                "do-retransmission", TRUE,          /* Enable retransmission for packet recovery */
                "buffer-mode", 1,                   /* Use slave mode for better sync */
                "retry", 5,                         /* More retry attempts */
                "timeout", 20000000,                /* 20 second timeout */
                "tcp-timeout", 20000000,            /* TCP timeout */
                "drop-on-latency", FALSE,           /* Don't drop frames - let jitter buffer handle it */
                "rtp-blocksize", 0,                 /* Use default RTP block size */
                "udp-buffer-size", 524288,          /* Larger UDP buffer for reordering (512KB) */
                "udp-reconnect", TRUE,              /* Allow UDP reconnection */
                "teardown-timeout", 5000000,        /* 5 second teardown timeout */
                "probation", 5,                     /* Increase probation period for reordering */
                NULL);
  
  /* Configure playsink for better synchronization (only valid properties) */
  g_object_set (self->playsink,
                "mute", FALSE,                      /* Ensure audio is not muted */
                "volume", 1.0,                      /* Set volume to 100% */
                NULL);
  
  /* Add elements to bin */
  gst_bin_add_many (GST_BIN (self), self->rtspsrc, self->playsink, NULL);
  
  /* Connect signals for dynamic pad connections */
  g_signal_connect (self->rtspsrc, "pad-added",
                   G_CALLBACK (on_pad_added), self);
  
  /* Initialize properties */
  self->volume = 1.0;
  self->mute = FALSE;
  self->gapless_enabled = TRUE;
  
  /* Initialize decoder elements to NULL - they'll be created dynamically */
  self->video_decoder = NULL;
  self->audio_decoder = NULL;
}

static void
on_pad_added (G_GNUC_UNUSED GstElement *element, GstPad *pad, CustomPlaybin *self)
{
  GstCaps *caps;
  GstStructure *structure;
  const gchar *media_type;
  const gchar *encoding_name;
  GstElement *decoder_bin = NULL;
  GstPad *sink_pad, *decoder_sink_pad;
  
  g_print ("RTSP pad added, analyzing...\n");
  
  caps = gst_pad_get_current_caps (pad);
  if (!caps) {
    g_print ("No caps available on pad\n");
    return;
  }
  
  structure = gst_caps_get_structure (caps, 0);
  media_type = gst_structure_get_name (structure);
  encoding_name = gst_structure_get_string (structure, "encoding-name");
  
  g_print ("Pad media type: %s", media_type);
  if (encoding_name) {
    g_print (", encoding: %s", encoding_name);
  }
  g_print ("\n");
  
  /* Handle RTP video streams */
  if (g_str_has_prefix (media_type, "application/x-rtp") && encoding_name) {
    if (g_str_equal (encoding_name, "H264")) {
      g_print ("Creating H.264 video decoder pipeline...\n");
      decoder_bin = create_h264_decoder_bin (self);
      if (decoder_bin) {
        self->video_decoder = decoder_bin;
        gst_bin_add (GST_BIN (self), decoder_bin);
        
        /* Link to playsink video */
        sink_pad = gst_element_request_pad_simple (self->playsink, "video_sink");
        if (sink_pad) {
          GstPad *decoder_src_pad = gst_element_get_static_pad (decoder_bin, "src");
          if (decoder_src_pad) {
            gst_pad_link (decoder_src_pad, sink_pad);
            gst_object_unref (decoder_src_pad);
          }
          gst_object_unref (sink_pad);
        }
      }
    } else if (g_str_equal (encoding_name, "H265")) {
      g_print ("Creating H.265 video decoder pipeline...\n");
      decoder_bin = create_h265_decoder_bin (self);
      if (decoder_bin) {
        self->video_decoder = decoder_bin;
        gst_bin_add (GST_BIN (self), decoder_bin);
        
        /* Link to playsink video */
        sink_pad = gst_element_request_pad_simple (self->playsink, "video_sink");
        if (sink_pad) {
          GstPad *decoder_src_pad = gst_element_get_static_pad (decoder_bin, "src");
          if (decoder_src_pad) {
            gst_pad_link (decoder_src_pad, sink_pad);
            gst_object_unref (decoder_src_pad);
          }
          gst_object_unref (sink_pad);
        }
      }
    } else if (g_str_has_prefix (encoding_name, "PCMA") || 
               g_str_has_prefix (encoding_name, "PCMU") ||
               g_str_equal (encoding_name, "L16")) {
      g_print ("Creating audio decoder pipeline for %s...\n", encoding_name);
      decoder_bin = create_audio_decoder_bin (self, encoding_name);
      if (decoder_bin) {
        self->audio_decoder = decoder_bin;
        gst_bin_add (GST_BIN (self), decoder_bin);
        
        /* Link to playsink audio */
        sink_pad = gst_element_request_pad_simple (self->playsink, "audio_sink");
        if (sink_pad) {
          GstPad *decoder_src_pad = gst_element_get_static_pad (decoder_bin, "src");
          if (decoder_src_pad) {
            gst_pad_link (decoder_src_pad, sink_pad);
            gst_object_unref (decoder_src_pad);
          }
          gst_object_unref (sink_pad);
        }
      }
    } else {
      g_print ("Unsupported RTP encoding: %s\n", encoding_name);
      gst_caps_unref (caps);
      return;
    }
  } else {
    g_print ("Unsupported media type: %s\n", media_type);
    gst_caps_unref (caps);
    return;
  }
  
  /* Link the RTSP pad to the decoder */
  if (decoder_bin) {
    decoder_sink_pad = gst_element_get_static_pad (decoder_bin, "sink");
    if (decoder_sink_pad) {
      GstPadLinkReturn link_result = gst_pad_link (pad, decoder_sink_pad);
      if (link_result == GST_PAD_LINK_OK) {
        g_print ("Successfully linked RTSP pad to decoder\n");
        gst_element_sync_state_with_parent (decoder_bin);
      } else {
        g_printerr ("Failed to link RTSP pad to decoder: %d\n", link_result);
      }
      gst_object_unref (decoder_sink_pad);
    }
  }
  
  gst_caps_unref (caps);
}

/* Create H.264 video decoder bin */
static GstElement *
create_h264_decoder_bin (G_GNUC_UNUSED CustomPlaybin *self)
{
  GstElement *bin, *jitterbuffer, *depay, *parse, *decoder, *convert, *queue;
  GstPad *sink_pad, *src_pad;
  
  bin = gst_bin_new ("h264-decoder");
  if (!bin) return NULL;
  
  /* Create decoder elements with jitter buffer for network resilience */
  jitterbuffer = gst_element_factory_make ("rtpjitterbuffer", "h264-jitterbuffer");
  depay = gst_element_factory_make ("rtph264depay", "h264-depay");
  parse = gst_element_factory_make ("h264parse", "h264-parse");
  decoder = gst_element_factory_make ("avdec_h264", "h264-decoder");
  queue = gst_element_factory_make ("queue", "video-queue");
  convert = gst_element_factory_make ("videoconvert", "video-convert");
  
  if (!jitterbuffer || !depay || !parse || !decoder || !queue || !convert) {
    g_printerr ("Failed to create H.264 decoder elements\n");
    if (bin) gst_object_unref (bin);
    return NULL;
  }
  
  /* Configure jitter buffer for better packet loss handling */
  g_object_set (jitterbuffer,
                "latency", 300,                 /* Slightly higher latency for reordering (300ms) */
                "drop-on-latency", FALSE,       /* Don't drop packets - let them reorder */
                "do-lost", TRUE,                /* Handle lost packets */
                "do-retransmission", TRUE,      /* Request retransmission */
                "rtx-delay", 10,                /* Faster retransmission (10ms) */
                "rtx-retry-timeout", 40,        /* Faster retry timeout (40ms) */
                "rtx-retry-period", 20,         /* Faster retry period (20ms) */
                "max-dropout-time", 1000,       /* Shorter dropout time (1s) */
                "max-misorder-time", 200,       /* Allow more reordering time (200ms) */
                "rtx-max-retries", 3,           /* Limit retransmission attempts */NULL);
  
  /* Configure video queue for buffering */
  g_object_set (queue,
                "max-size-buffers", 20,         /* Reduced buffer count (20 frames) */
                "max-size-time", 500000000,     /* Reduced buffer time (500ms) */
                "max-size-bytes", 5242880,      /* Reduced buffer size (5MB) */
                "leaky", 2,                     /* Drop old buffers when full */
                NULL);
  
  /* Configure parser for better error resilience */
  g_object_set (parse,
                "config-interval", 1,           /* Send config more frequently (1s) */
                NULL);
  
  /* Configure H.264 decoder for better error resilience and reference frame handling */
  g_object_set (decoder,
                "skip-frame", 0,                /* Don't skip frames */
                "max-threads", 0,               /* Auto-detect threads */
                "lowres", 0,                    /* Full resolution */
                "thread-type", 3,               /* Frame + slice threading */
                NULL);
  
  /* Add elements to bin */
  gst_bin_add_many (GST_BIN (bin), jitterbuffer, depay, parse, decoder, queue, convert, NULL);
  
  /* Link elements */
  if (!gst_element_link_many (jitterbuffer, depay, parse, decoder, queue, convert, NULL)) {
    g_printerr ("Failed to link H.264 decoder elements\n");
    gst_object_unref (bin);
    return NULL;
  }
  
  /* Create ghost pads */
  sink_pad = gst_element_get_static_pad (jitterbuffer, "sink");
  gst_element_add_pad (bin, gst_ghost_pad_new ("sink", sink_pad));
  gst_object_unref (sink_pad);
  
  src_pad = gst_element_get_static_pad (convert, "src");
  gst_element_add_pad (bin, gst_ghost_pad_new ("src", src_pad));
  gst_object_unref (src_pad);
  
  return bin;
}

/* Create H.265 video decoder bin */
static GstElement *
create_h265_decoder_bin (G_GNUC_UNUSED CustomPlaybin *self)
{
  GstElement *bin, *jitterbuffer, *depay, *parse, *decoder, *convert, *queue;
  GstPad *sink_pad, *src_pad;
  
  bin = gst_bin_new ("h265-decoder");
  if (!bin) return NULL;
  
  /* Create decoder elements with jitter buffer for network resilience */
  jitterbuffer = gst_element_factory_make ("rtpjitterbuffer", "h265-jitterbuffer");
  depay = gst_element_factory_make ("rtph265depay", "h265-depay");
  parse = gst_element_factory_make ("h265parse", "h265-parse");
  decoder = gst_element_factory_make ("avdec_h265", "h265-decoder");
  queue = gst_element_factory_make ("queue", "video-queue");
  convert = gst_element_factory_make ("videoconvert", "video-convert");
  
  if (!jitterbuffer || !depay || !parse || !decoder || !queue || !convert) {
    g_printerr ("Failed to create H.265 decoder elements\n");
    if (bin) gst_object_unref (bin);
    return NULL;
  }
  
  /* Configure jitter buffer for better packet loss handling */
  g_object_set (jitterbuffer,
                "latency", 300,                 /* Slightly higher latency for reordering (300ms) */
                "drop-on-latency", FALSE,       /* Don't drop packets - let them reorder */
                "do-lost", TRUE,                /* Handle lost packets */
                "do-retransmission", TRUE,      /* Request retransmission */
                "rtx-delay", 10,                /* Faster retransmission (10ms) */
                "rtx-retry-timeout", 40,        /* Faster retry timeout (40ms) */
                "rtx-retry-period", 20,         /* Faster retry period (20ms) */
                "max-dropout-time", 1000,       /* Shorter dropout time (1s) */
                "max-misorder-time", 200,       /* Allow more reordering time (200ms) */
                "rtx-max-retries", 3,           /* Limit retransmission attempts */NULL);
  
  /* Configure video queue for buffering */
  g_object_set (queue,
                "max-size-buffers", 20,         /* Reduced buffer count (20 frames) */
                "max-size-time", 500000000,     /* Reduced buffer time (500ms) */
                "max-size-bytes", 5242880,      /* Reduced buffer size (5MB) */
                "leaky", 2,                     /* Drop old buffers when full */
                NULL);
  
  /* Configure parser for better error resilience */
  g_object_set (parse,
                "config-interval", 1,           /* Send config more frequently (1s) */
                NULL);
  
  /* Configure H.265 decoder for better error resilience and reference frame handling */
  g_object_set (decoder,
                "skip-frame", 0,                /* Don't skip frames */
                "max-threads", 0,               /* Auto-detect threads */
                "lowres", 0,                    /* Full resolution */
                "thread-type", 3,               /* Frame + slice threading */
                NULL);
  
  /* Add elements to bin */
  gst_bin_add_many (GST_BIN (bin), jitterbuffer, depay, parse, decoder, queue, convert, NULL);
  
  /* Link elements */
  if (!gst_element_link_many (jitterbuffer, depay, parse, decoder, queue, convert, NULL)) {
    g_printerr ("Failed to link H.265 decoder elements\n");
    gst_object_unref (bin);
    return NULL;
  }
  
  /* Create ghost pads */
  sink_pad = gst_element_get_static_pad (jitterbuffer, "sink");
  gst_element_add_pad (bin, gst_ghost_pad_new ("sink", sink_pad));
  gst_object_unref (sink_pad);
  
  src_pad = gst_element_get_static_pad (convert, "src");
  gst_element_add_pad (bin, gst_ghost_pad_new ("src", src_pad));
  gst_object_unref (src_pad);
  
  return bin;
}

/* Create audio decoder bin */
static GstElement *
create_audio_decoder_bin (G_GNUC_UNUSED CustomPlaybin *self, const gchar *encoding_name)
{
  GstElement *bin, *jitterbuffer, *depay, *decoder, *convert, *queue;
  GstPad *sink_pad, *src_pad;
  const gchar *depay_name;
  
  bin = gst_bin_new ("audio-decoder");
  if (!bin) return NULL;
  
  /* Select appropriate depayloader */
  if (g_str_equal (encoding_name, "PCMA")) {
    depay_name = "rtppcmadepay";
  } else if (g_str_equal (encoding_name, "PCMU")) {
    depay_name = "rtppcmudepay";
  } else if (g_str_equal (encoding_name, "L16")) {
    depay_name = "rtpL16depay";
  } else {
    g_printerr ("Unsupported audio encoding: %s\n", encoding_name);
    gst_object_unref (bin);
    return NULL;
  }
  
  /* Create decoder elements with jitter buffer */
  jitterbuffer = gst_element_factory_make ("rtpjitterbuffer", "audio-jitterbuffer");
  depay = gst_element_factory_make (depay_name, "audio-depay");
  /* Select appropriate decoder based on encoding */
  if (g_str_equal (encoding_name, "PCMA")) {
    decoder = gst_element_factory_make ("alawdec", "audio-decoder");
  } else if (g_str_equal (encoding_name, "PCMU")) {
    decoder = gst_element_factory_make ("mulawdec", "audio-decoder");
  } else {
    decoder = NULL; /* L16 doesn't need a decoder */
  }
  queue = gst_element_factory_make ("queue", "audio-queue");
  convert = gst_element_factory_make ("audioconvert", "audio-convert");
  
  if (!jitterbuffer || !depay || !queue || !convert) {
    g_printerr ("Failed to create audio decoder elements\n");
    if (bin) gst_object_unref (bin);
    return NULL;
  }
  
  /* Configure audio jitter buffer */
  g_object_set (jitterbuffer,
                "latency", 200,                 /* 200ms jitter buffer for audio */
                "drop-on-latency", TRUE,        /* Drop late packets to prevent stalling */
                "do-lost", TRUE,                /* Handle lost packets */
                "do-retransmission", TRUE,      /* Request retransmission */
                "rtx-delay", 20,                /* Lower delay for audio (20ms) */
                "rtx-retry-timeout", 80,        /* Retry timeout (80ms) */
                "max-dropout-time", 3000,       /* Max dropout time (3s) */
                "max-misorder-time", 1000,      /* Max misordering time (1s) */
                NULL);
  
  /* Configure audio queue */
  g_object_set (queue,
                "max-size-buffers", 100,        /* Buffer more audio frames */
                "max-size-time", 1000000000,    /* 1 second of audio data */
                "max-size-bytes", 1048576,      /* 1MB buffer */
                "leaky", 2,                     /* Drop old buffers when full */
                NULL);
  
  /* Add elements to bin */
  if (decoder) {
    gst_bin_add_many (GST_BIN (bin), jitterbuffer, depay, decoder, queue, convert, NULL);
    if (!gst_element_link_many (jitterbuffer, depay, decoder, queue, convert, NULL)) {
      g_printerr ("Failed to link audio decoder elements\n");
      gst_object_unref (bin);
      return NULL;
    }
  } else {
    /* For L16, we don't need a decoder */
    gst_bin_add_many (GST_BIN (bin), jitterbuffer, depay, queue, convert, NULL);
    if (!gst_element_link_many (jitterbuffer, depay, queue, convert, NULL)) {
      g_printerr ("Failed to link audio elements\n");
      gst_object_unref (bin);
      return NULL;
    }
  }
  
  /* Create ghost pads */
  sink_pad = gst_element_get_static_pad (jitterbuffer, "sink");
  gst_element_add_pad (bin, gst_ghost_pad_new ("sink", sink_pad));
  gst_object_unref (sink_pad);
  
  src_pad = gst_element_get_static_pad (convert, "src");
  gst_element_add_pad (bin, gst_ghost_pad_new ("src", src_pad));
  gst_object_unref (src_pad);
  
  return bin;
}

/* Error handling for RTSP source */
static void
on_rtspsrc_error (G_GNUC_UNUSED GstElement *element, GError *error, gchar *debug, CustomPlaybin *self)
{
  g_print ("RTSP source error: %s\n", error ? error->message : "Unknown error");
  if (debug) {
    g_print ("Debug info: %s\n", debug);
  }
  
  /* Attempt to reconnect after a delay */
  g_print ("Attempting to reconnect to RTSP stream...\n");
  
  /* Reset the RTSP source state and try again */
  gst_element_set_state (self->rtspsrc, GST_STATE_NULL);
  g_usleep (1000000); /* Wait 1 second */
  gst_element_set_state (self->rtspsrc, GST_STATE_PLAYING);
}

/* Gapless playback support */
static void
on_about_to_finish (G_GNUC_UNUSED GstElement *element, CustomPlaybin *self)
{
  /* Emit signal to application for next URI */
  g_signal_emit (self, custom_playbin_signals[SIGNAL_ABOUT_TO_FINISH], 0);
  
  /* If next URI is set, prepare for gapless transition */
  if (self->next_uri) {
    g_object_set (self->rtspsrc, "location", self->next_uri, NULL);
    g_free (self->current_uri);
    self->current_uri = g_strdup (self->next_uri);
    g_free (self->next_uri);
    self->next_uri = NULL;
  }
}

/* Property setters/getters */
static void
custom_playbin_set_property (GObject *object, guint prop_id,
                             const GValue *value, GParamSpec *pspec)
{
  CustomPlaybin *self = CUSTOM_PLAYBIN (object);
  
  switch (prop_id) {
    case PROP_URI:
      custom_playbin_set_uri (self, g_value_get_string (value));
      break;
    case PROP_VOLUME:
      self->volume = g_value_get_double (value);
      if (self->playsink)
        g_object_set (self->playsink, "volume", self->volume, NULL);
      break;
    case PROP_MUTE:
      self->mute = g_value_get_boolean (value);
      if (self->playsink)
        g_object_set (self->playsink, "mute", self->mute, NULL);
      break;
    case PROP_AUDIO_SINK:
      if (self->playsink)
        g_object_set (self->playsink, "audio-sink", g_value_get_object (value), NULL);
      break;
    case PROP_VIDEO_SINK:
      if (self->playsink)
        g_object_set (self->playsink, "video-sink", g_value_get_object (value), NULL);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
      break;
  }
}

static void
custom_playbin_get_property (GObject *object, guint prop_id,
                             GValue *value, GParamSpec *pspec)
{
  CustomPlaybin *self = CUSTOM_PLAYBIN (object);
  
  switch (prop_id) {
    case PROP_URI:
      g_value_set_string (value, self->uri);
      break;
    case PROP_VOLUME:
      g_value_set_double (value, self->volume);
      break;
    case PROP_MUTE:
      g_value_set_boolean (value, self->mute);
      break;
    case PROP_AUDIO_SINK:
      if (self->playsink)
        g_object_get_property (G_OBJECT (self->playsink), "audio-sink", value);
      break;
    case PROP_VIDEO_SINK:
      if (self->playsink)
        g_object_get_property (G_OBJECT (self->playsink), "video-sink", value);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
      break;
  }
}

static void
custom_playbin_class_init (CustomPlaybinClass *klass)
{
  GObjectClass *gobject_class = G_OBJECT_CLASS (klass);
  
  gobject_class->set_property = custom_playbin_set_property;
  gobject_class->get_property = custom_playbin_get_property;
  
  /* Install properties */
  g_object_class_install_property (gobject_class, PROP_URI,
    g_param_spec_string ("uri", "URI", "URI to play",
                        NULL, G_PARAM_READWRITE));
  
  g_object_class_install_property (gobject_class, PROP_VOLUME,
    g_param_spec_double ("volume", "Volume", "Audio volume",
                        0.0, 10.0, 1.0, G_PARAM_READWRITE));
  
  g_object_class_install_property (gobject_class, PROP_MUTE,
    g_param_spec_boolean ("mute", "Mute", "Audio mute",
                         FALSE, G_PARAM_READWRITE));
  
  g_object_class_install_property (gobject_class, PROP_AUDIO_SINK,
    g_param_spec_object ("audio-sink", "Audio sink", "Audio sink element",
                        GST_TYPE_ELEMENT, G_PARAM_READWRITE));
  
  g_object_class_install_property (gobject_class, PROP_VIDEO_SINK,
    g_param_spec_object ("video-sink", "Video sink", "Video sink element",
                        GST_TYPE_ELEMENT, G_PARAM_READWRITE));
  
  /* Install signals */
  custom_playbin_signals[SIGNAL_ABOUT_TO_FINISH] =
    g_signal_new ("about-to-finish", G_TYPE_FROM_CLASS (klass),
                  G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                  G_TYPE_NONE, 0);
}

/* Public API */
CustomPlaybin *
custom_playbin_new (void)
{
  return g_object_new (CUSTOM_TYPE_PLAYBIN, NULL);
}

void
custom_playbin_set_uri (CustomPlaybin *self, const gchar *uri)
{
  g_return_if_fail (CUSTOM_IS_PLAYBIN (self));
  
  g_free (self->uri);
  self->uri = g_strdup (uri);
  
  if (self->rtspsrc) {
    g_object_set (self->rtspsrc, "location", uri, NULL);
    g_print ("Set RTSP location to: %s\n", uri);
  }
}

// Add to custom_playbin.c - implement GstColorBalance interface

static void
custom_playbin_colorbalance_init (GstColorBalanceInterface *iface)
{
  iface->list_channels = custom_playbin_colorbalance_list_channels;
  iface->set_value = custom_playbin_colorbalance_set_value;
  iface->get_value = custom_playbin_colorbalance_get_value;
}

/* G_DEFINE_TYPE with interface implementation */
G_DEFINE_TYPE_WITH_CODE (CustomPlaybin, custom_playbin, GST_TYPE_BIN,
  G_IMPLEMENT_INTERFACE (GST_TYPE_COLOR_BALANCE,
                         custom_playbin_colorbalance_init))

static const GList *
custom_playbin_colorbalance_list_channels (GstColorBalance *balance)
{
  CustomPlaybin *self = CUSTOM_PLAYBIN (balance);
  
  /* Delegate to video sink if it supports color balance */
  if (self->video_sink && GST_IS_COLOR_BALANCE (self->video_sink)) {
    return gst_color_balance_list_channels (GST_COLOR_BALANCE (self->video_sink));
  }
  
  return NULL;
}

static void
custom_playbin_colorbalance_set_value (GstColorBalance *balance,
                                      GstColorBalanceChannel *channel,
                                      gint value)
{
  CustomPlaybin *self = CUSTOM_PLAYBIN (balance);
  
  if (self->video_sink && GST_IS_COLOR_BALANCE (self->video_sink)) {
    gst_color_balance_set_value (GST_COLOR_BALANCE (self->video_sink),
                                channel, value);
  }
}

static gint
custom_playbin_colorbalance_get_value (GstColorBalance *balance,
                                      GstColorBalanceChannel *channel)
{
  CustomPlaybin *self = CUSTOM_PLAYBIN (balance);
  
  if (self->video_sink && GST_IS_COLOR_BALANCE (self->video_sink)) {
    return gst_color_balance_get_value (GST_COLOR_BALANCE (self->video_sink),
                                       channel);
  }
  
  return 0;
}
