#include "custom_playbin.h"
#include <signal.h>
#include <glib-unix.h>

static GMainLoop *main_loop = NULL;

/* Simple implementation of get_next_track_uri - replace with your own logic */
static const gchar *
get_next_track_uri (void)
{
  /* This is a placeholder - implement your playlist logic here */
  return NULL; /* Return NULL if no next track */
}

static void
on_about_to_finish (CustomPlaybin *playbin, G_GNUC_UNUSED gpointer user_data)
{
  /* Set next URI for gapless playback */
  const gchar *next_uri = get_next_track_uri ();
  if (next_uri) {
    g_object_set (playbin, "uri", next_uri, NULL);
  }
}

/* Bus message handler for debugging and error handling */
static gboolean
bus_message_handler (G_GNUC_UNUSED GstBus *bus, GstMessage *message, gpointer user_data)
{
  CustomPlaybin *playbin = CUSTOM_PLAYBIN (user_data);
  
  switch (GST_MESSAGE_TYPE (message)) {
    case GST_MESSAGE_ERROR: {
      GError *error;
      gchar *debug_info;
      
      gst_message_parse_error (message, &error, &debug_info);
      g_printerr ("Error from element %s: %s\n",
                  GST_OBJECT_NAME (message->src), error->message);
      g_printerr ("Debug info: %s\n", debug_info ? debug_info : "none");
      
      g_clear_error (&error);
      g_free (debug_info);
      
      /* Quit main loop on error */
      if (main_loop)
        g_main_loop_quit (main_loop);
      break;
    }
    
    case GST_MESSAGE_WARNING: {
      GError *warning;
      gchar *debug_info;
      
      gst_message_parse_warning (message, &warning, &debug_info);
      g_print ("Warning from element %s: %s\n",
               GST_OBJECT_NAME (message->src), warning->message);
      g_print ("Debug info: %s\n", debug_info ? debug_info : "none");
      
      g_clear_error (&warning);
      g_free (debug_info);
      break;
    }
    
    case GST_MESSAGE_INFO: {
      GError *info;
      gchar *debug_info;
      
      gst_message_parse_info (message, &info, &debug_info);
      g_print ("Info from element %s: %s\n",
               GST_OBJECT_NAME (message->src), info->message);
      g_print ("Debug info: %s\n", debug_info ? debug_info : "none");
      
      g_clear_error (&info);
      g_free (debug_info);
      break;
    }
    
    case GST_MESSAGE_STATE_CHANGED: {
      GstState old_state, new_state, pending_state;
      
      gst_message_parse_state_changed (message, &old_state, &new_state, &pending_state);
      
      /* Only show state changes from the main pipeline */
      if (GST_MESSAGE_SRC (message) == GST_OBJECT (playbin)) {
        g_print ("Pipeline state changed from %s to %s\n",
                 gst_element_state_get_name (old_state),
                 gst_element_state_get_name (new_state));
        
        /* If we reached PLAYING state, print success message */
        if (new_state == GST_STATE_PLAYING) {
          g_print ("*** Successfully started playback! ***\n");
        }
      }
      break;
    }
    
    case GST_MESSAGE_EOS:
      g_print ("End of stream reached\n");
      if (main_loop)
        g_main_loop_quit (main_loop);
      break;
      
    case GST_MESSAGE_BUFFERING: {
      gint percent;
      gst_message_parse_buffering (message, &percent);
      g_print ("Buffering... %d%%\n", percent);
      break;
    }
    
    case GST_MESSAGE_CLOCK_LOST:
      g_print ("Clock lost, restarting playback\n");
      gst_element_set_state (GST_ELEMENT (playbin), GST_STATE_PAUSED);
      gst_element_set_state (GST_ELEMENT (playbin), GST_STATE_PLAYING);
      break;
      
    default:
      /* Uncomment to see all messages */
      /* g_print ("Got message: %s\n", GST_MESSAGE_TYPE_NAME (message)); */
      break;
  }
  
  return TRUE;
}

/* Signal handler for Ctrl+C */
static gboolean
handle_interrupt (G_GNUC_UNUSED gpointer user_data)
{
  g_print ("\nInterrupt received, stopping playback...\n");
  if (main_loop)
    g_main_loop_quit (main_loop);
  return FALSE;
}

int main (int argc, char *argv[])
{
  CustomPlaybin *playbin;
  GstElement *pipeline;
  GstBus *bus;
  GstElement *video_sink;
  GstStateChangeReturn ret;
  const gchar *rtsp_uri = "rtsp://ardupilot:8554/test";
  
  /* Check for URI argument */
  if (argc > 1) {
    rtsp_uri = argv[1];
  }
  
  /* Initialize GStreamer */
  gst_init (&argc, &argv);
  
  /* Enable debug output */
  g_print ("GStreamer Custom Playbin RTSP Player\n");
  g_print ("====================================\n");
  g_print ("RTSP URI: %s\n", rtsp_uri);
  g_print ("Press Ctrl+C to stop playback\n");
  g_print ("Debug: GST_DEBUG can be set for more verbose output\n");
  g_print ("Example: GST_DEBUG=3 ./gst-play-mod\n\n");
  
  /* Test RTSP connectivity with a simple pipeline first */
  g_print ("Testing RTSP connectivity...\n");
  GstElement *test_pipeline = gst_parse_launch ("rtspsrc name=src ! fakesink", NULL);
  if (test_pipeline) {
    g_object_set (gst_bin_get_by_name (GST_BIN (test_pipeline), "src"), "location", rtsp_uri, NULL);
    GstStateChangeReturn test_ret = gst_element_set_state (test_pipeline, GST_STATE_PAUSED);
    
    if (test_ret == GST_STATE_CHANGE_FAILURE) {
      g_printerr ("ERROR: Cannot connect to RTSP server at %s\n", rtsp_uri);
      g_printerr ("Please check:\n");
      g_printerr ("1. The RTSP server is running\n");
      g_printerr ("2. The URI is correct\n");
      g_printerr ("3. Network connectivity\n");
      gst_object_unref (test_pipeline);
      return -1;
    } else {
      g_print ("RTSP connectivity test passed\n");
    }
    
    gst_element_set_state (test_pipeline, GST_STATE_NULL);
    gst_object_unref (test_pipeline);
  }
  
  /* Create custom playbin with RTSP support */
  g_print ("Creating custom playbin for RTSP support...\n");
  playbin = custom_playbin_new ();
  if (!playbin) {
    g_printerr ("ERROR: Failed to create custom playbin\n");
    return -1;
  }
  g_print ("Custom playbin created successfully\n");
  
  /* Create and configure video sink for window output */
  g_print ("Creating video sink for %s session...\n", 
           g_getenv("XDG_SESSION_TYPE") ? g_getenv("XDG_SESSION_TYPE") : "unknown");
  
  /* Try video sinks in order of preference based on environment */
  const char *session_type = g_getenv("XDG_SESSION_TYPE");
  if (session_type && g_strcmp0(session_type, "wayland") == 0) {
    g_print ("Trying waylandsink for Wayland session...\n");
    video_sink = gst_element_factory_make ("waylandsink", "video-sink");
  }
  
  if (!video_sink) {
    g_print ("Trying autovideosink...\n");
    video_sink = gst_element_factory_make ("autovideosink", "video-sink");
  }
  
  if (!video_sink) {
    g_printerr ("WARNING: autovideosink not available, trying xvimagesink...\n");
    video_sink = gst_element_factory_make ("xvimagesink", "video-sink");
  }
  
  if (!video_sink) {
    g_printerr ("WARNING: xvimagesink not available, trying ximagesink...\n");
    video_sink = gst_element_factory_make ("ximagesink", "video-sink");
  }
  
      if (!video_sink) {
        g_printerr ("ERROR: No suitable video sink found!\n");
        g_object_unref (playbin);
        return -1;
      }  g_print ("Video sink created: %s\n", GST_ELEMENT_NAME (video_sink));
  
  /* Configure video sink properties for better visibility */
  if (g_str_has_suffix(GST_ELEMENT_NAME(video_sink), "sink")) {
    g_print ("Configuring video sink properties...\n");
    g_object_set (video_sink, 
                  "sync", FALSE,  /* Don't sync to clock for faster startup */
                  NULL);
    
    /* Try to set window title if supported */
    if (g_object_class_find_property(G_OBJECT_GET_CLASS(video_sink), "window-title")) {
      g_object_set (video_sink, "window-title", "RTSP Video Stream", NULL);
    }
  }
  
  /* Configure the custom video sink in playsink */
  
  /* Create a pipeline to contain our custom playbin and set up bus */
  g_print ("Creating pipeline and setting up bus message handling...\n");
  pipeline = gst_pipeline_new ("main-pipeline");
  gst_bin_add (GST_BIN (pipeline), GST_ELEMENT (playbin));
  
  bus = gst_element_get_bus (pipeline);
  if (bus) {
    gst_bus_add_watch (bus, bus_message_handler, playbin);
    gst_object_unref (bus);
    g_print ("Bus message handling set up successfully\n");
  } else {
    g_printerr ("ERROR: Could not get bus from pipeline\n");
    return -1;
  }
  
  /* Connect signals - about-to-finish is available on standard playbin */
  g_signal_connect (playbin, "about-to-finish",
                   G_CALLBACK (on_about_to_finish), NULL);
  
  /* Configure playbin properties */
  g_print ("Configuring custom playbin properties...\n");
  
  /* Set the URI which will configure the RTSP source */
  custom_playbin_set_uri (playbin, rtsp_uri);
  
  /* Configure playsink with our custom video sink */
  g_object_set (playbin->playsink,
               "video-sink", video_sink,
               "volume", 0.8,
               NULL);
  
  /* Color balance example - check if video sink supports it */
  g_print ("Checking color balance support...\n");
  if (GST_IS_COLOR_BALANCE (video_sink)) {
    const GList *channels = gst_color_balance_list_channels (GST_COLOR_BALANCE (video_sink));
    g_print ("Video sink color balance interface available with %d channels\n", 
             g_list_length ((GList*)channels));
  } else if (GST_IS_COLOR_BALANCE (playbin)) {
    const GList *channels = gst_color_balance_list_channels (GST_COLOR_BALANCE (playbin));
    g_print ("Playbin color balance interface available with %d channels\n", 
             g_list_length ((GList*)channels));
  } else {
    g_print ("No color balance interface available\n");
  }
  
  /* Set up signal handler for Ctrl+C */
  g_unix_signal_add (SIGINT, handle_interrupt, NULL);
  g_unix_signal_add (SIGTERM, handle_interrupt, NULL);
  
  /* Start playback */
  g_print ("Starting playback...\n");
  ret = gst_element_set_state (pipeline, GST_STATE_PLAYING);
  
  if (ret == GST_STATE_CHANGE_FAILURE) {
    g_printerr ("ERROR: Failed to start playback\n");
    gst_object_unref (pipeline);
    return -1;
  } else if (ret == GST_STATE_CHANGE_ASYNC) {
    g_print ("State change is async, waiting...\n");
  } else {
    g_print ("State changed successfully\n");
  }
  
  /* Create and run main loop */
  main_loop = g_main_loop_new (NULL, FALSE);
  g_print ("Starting main loop... (Press Ctrl+C to quit)\n");
  g_main_loop_run (main_loop);
  
  /* Cleanup */
  g_print ("\nCleaning up...\n");
  gst_element_set_state (pipeline, GST_STATE_NULL);
  gst_object_unref (pipeline);
  g_main_loop_unref (main_loop);
  
  g_print ("Goodbye!\n");
  return 0;
}