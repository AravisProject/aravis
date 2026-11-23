/* Aravis - Digital camera library
 *
 * Copyright © 2006 Eric Jonas <jonas@mit.edu>
 * Copyright © 2006 Antoine Tremblay <hexa00@gmail.com>
 * Copyright © 2010 United States Government, Joshua M. Doe <joshua.doe@us.army.mil>
 * Copyright © 2009-2025 Emmanuel Pacaud <emmanuel.pacaud@free.fr>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, see <http://www.gnu.org/licenses/>.
 *
 * Author: Emmanuel Pacaud <emmanuel.pacaud@free.fr>
 */

/**
 * SECTION:element-aravissrc
 *
 * Source using the Aravis vision library
 *
 * <refsect2>
 * <title>Example launch line</title>
 * |[
 * gst-launch -v aravissrc ! video/x-raw,format=UYVY,width=512,height=512,framerate=25/1 ! autovideosink
 * ]|
 * </refsect2>
 */

#include <gstaravis.h>
#include <arvgvspprivate.h>
#include <time.h>
#include <string.h>
#include <stdio.h>

/* TODO: Add l10n */
#define _(x) (x)

#define GST_ARAVIS_DEFAULT_N_BUFFERS		50
#define GST_ARAVIS_BUFFER_TIMEOUT_DEFAULT	2000000
#define GST_ARAVIS_WAIT_TIMEOUT_CHUNK_US        100000

typedef struct {
	GWeakRef stream_weak_ref;
	ArvBuffer *arv_buffer;
} GstAravisBufferData;

static void
gst_aravis_buffer_data_free (gpointer user_data)
{
	GstAravisBufferData *data = user_data;
	ArvStream *stream = g_weak_ref_get (&data->stream_weak_ref);

	if (stream != NULL) {
		arv_stream_push_buffer (stream, data->arv_buffer);
		g_object_unref (stream);
	} else {
		g_object_unref (data->arv_buffer);
	}

	g_weak_ref_clear (&data->stream_weak_ref);
	g_free (data);
}

/* Name of the GstCustomMeta carrying the chunk values (GStreamer >= 1.20):
 *   GstCustomMeta *meta = gst_buffer_get_custom_meta (buffer, GST_ARAVIS_CHUNK_META_NAME);
 *   GstStructure *chunks = gst_custom_meta_get_structure (meta); */
#define GST_ARAVIS_CHUNK_META_NAME "GstAravisChunkMeta"

GST_DEBUG_CATEGORY_STATIC (aravis_debug);
#define GST_CAT_DEFAULT aravis_debug

enum
{
  PROP_CAMERA_NAME = 1,
  PROP_CAMERA,
  PROP_GAIN,
  PROP_GAIN_AUTO,
  PROP_EXPOSURE,
  PROP_EXPOSURE_AUTO,
  PROP_GAMMA,
  PROP_H_BINNING,
  PROP_V_BINNING,
  PROP_OFFSET_X,
  PROP_OFFSET_Y,
  PROP_PACKET_DELAY,
  PROP_PACKET_SIZE,
  PROP_AUTO_PACKET_SIZE,
  PROP_PACKET_RESEND,
  PROP_FEATURES,
  PROP_NUM_ARV_BUFFERS,
  PROP_USB_MODE,
  PROP_STREAM,
  PROP_TRIGGER,
  PROP_ADD_REFERENCE_TIMESTAMP_META,
  PROP_TIMEOUT_POLICY,
  PROP_TIMING_MODE,
  PROP_CHUNKS,
  PROP_CHUNKS_CONFIGURE,
  N_PROPERTIES
};

static GParamSpec *properties[N_PROPERTIES];

enum
{
        /* actions */
        SIGNAL_SOFTWARE_TRIGGER,
        SIGNAL_SET_FEATURES,
        SIGNAL_SET_BOOLEAN_FEATURE,
        SIGNAL_SET_INTEGER_FEATURE,
        SIGNAL_SET_FLOAT_FEATURE,
        LAST_SIGNAL
};

static guint gst_aravis_signals[LAST_SIGNAL] = { 0 };

#define GST_TYPE_ARV_AUTO (gst_arv_auto_get_type())
static GType
gst_arv_auto_get_type (void)
{
	static GType arv_auto_type = 0;

	static const GEnumValue arv_autos[] = {
		{ARV_AUTO_OFF, "Off", "off"},
		{ARV_AUTO_ONCE, "Once", "once"},
		{ARV_AUTO_CONTINUOUS, "Continuous", "on"},
		{0, NULL, NULL},
	};

	if (!arv_auto_type)
	{
		arv_auto_type = g_enum_register_static("GstArvAuto", arv_autos);
	}
	return arv_auto_type;
}

#define GST_TYPE_ARV_USB_MODE (gst_arv_usb_mode_get_type())
static GType
gst_arv_usb_mode_get_type (void)
{
	static GType arv_usb_mode_type = 0;

	static const GEnumValue arv_usb_modes[] = {
		{ARV_UV_USB_MODE_SYNC, "Synchronous", "sync"},
		{ARV_UV_USB_MODE_ASYNC, "Asynchronous", "async"},
		{ARV_UV_USB_MODE_DEFAULT, "Default", "default"},
		{0, NULL, NULL},
	};

	if (!arv_usb_mode_type)
	{
		arv_usb_mode_type = g_enum_register_static("GstArvUsbMode", arv_usb_modes);
	}
	return arv_usb_mode_type;
}

#define GST_TYPE_ARV_TIMEOUT_POLICY (gst_aravis_timeout_policy_get_type())
static GType
gst_aravis_timeout_policy_get_type (void)
{
	static GType timeout_policy_type = 0;

	static const GEnumValue timeout_policies[] = {
		{GST_ARAVIS_TIMEOUT_POLICY_ERROR, "Error", "error"},
		{GST_ARAVIS_TIMEOUT_POLICY_WAIT, "Wait", "wait"},
		{0, NULL, NULL},
	};

	if (!timeout_policy_type)
		timeout_policy_type = g_enum_register_static ("GstAravisTimeoutPolicy", timeout_policies);

	return timeout_policy_type;
}

#define GST_TYPE_ARV_TIMING_MODE (gst_aravis_timing_mode_get_type())
static GType
gst_aravis_timing_mode_get_type (void)
{
	static GType timing_mode_type = 0;

	static const GEnumValue timing_modes[] = {
		{GST_ARAVIS_TIMING_MODE_FIXED, "Fixed", "fixed"},
		{GST_ARAVIS_TIMING_MODE_SPARSE, "Sparse", "sparse"},
		{0, NULL, NULL},
	};

	if (!timing_mode_type)
		timing_mode_type = g_enum_register_static ("GstAravisTimingMode", timing_modes);

	return timing_mode_type;
}

G_DEFINE_TYPE (GstAravis, gst_aravis, GST_TYPE_PUSH_SRC);

static GstStaticPadTemplate aravis_src_template = GST_STATIC_PAD_TEMPLATE ("src",
									   GST_PAD_SRC,
									   GST_PAD_ALWAYS,
									   GST_STATIC_CAPS ("ANY"));

static gboolean
gst_aravis_uses_fixed_timing (GstAravis *gst_aravis)
{
	g_return_val_if_fail (GST_IS_ARAVIS (gst_aravis), FALSE);

	/* Preserve legacy behavior: configuring an external trigger means
	 * timing is effectively sparse unless the implementation grows an
	 * explicit override model later. */
	return gst_aravis->timing_mode == GST_ARAVIS_TIMING_MODE_FIXED &&
	       gst_aravis->trigger_source == NULL;
}

static GstCaps *
gst_aravis_get_all_camera_caps (GstAravis *gst_aravis, GError **error)
{
	GError *local_error = NULL;
	GstCaps *caps;
	gint64 *pixel_formats = NULL;
	double min_frame_rate, max_frame_rate;
	int min_height, min_width;
	int max_height, max_width;
	unsigned int n_pixel_formats, i;
	int min_frame_rate_numerator;
	int min_frame_rate_denominator;
	int max_frame_rate_numerator;
	int max_frame_rate_denominator;
	gboolean use_frame_rate;

	g_return_val_if_fail (GST_IS_ARAVIS (gst_aravis), NULL);

	if (!ARV_IS_CAMERA (gst_aravis->camera))
		return NULL;

	GST_LOG_OBJECT (gst_aravis, "Get all camera caps");

	arv_camera_get_width_bounds (gst_aravis->camera, &min_width, &max_width, &local_error);
	if (!local_error) arv_camera_get_height_bounds (gst_aravis->camera, &min_height, &max_height, &local_error);
	if (!local_error) pixel_formats = arv_camera_dup_available_pixel_formats (gst_aravis->camera, &n_pixel_formats,
										  &local_error);
	use_frame_rate = gst_aravis_uses_fixed_timing (gst_aravis) &&
			 arv_camera_is_frame_rate_available (gst_aravis->camera, NULL);

	if (use_frame_rate) {
		if (!local_error) arv_camera_get_frame_rate_bounds (gst_aravis->camera,
								    &min_frame_rate, &max_frame_rate, &local_error);
		if (!local_error) {
			gst_util_double_to_fraction (min_frame_rate, &min_frame_rate_numerator, &min_frame_rate_denominator);
			gst_util_double_to_fraction (max_frame_rate, &max_frame_rate_numerator, &max_frame_rate_denominator);
		}
	}
	if (local_error) {
		g_propagate_error (error, local_error);
		g_free (pixel_formats);
		return NULL;
	}

	caps = gst_caps_new_empty ();
	for (i = 0; i < n_pixel_formats; i++) {
		const char *caps_string;

		caps_string = arv_pixel_format_to_gst_caps_string (pixel_formats[i]);

		if (caps_string != NULL) {
			GstStructure *structure;

			structure = gst_structure_from_string (caps_string, NULL);
			gst_structure_set (structure,
					   "width", GST_TYPE_INT_RANGE, min_width, max_width,
					   "height", GST_TYPE_INT_RANGE, min_height, max_height,
					   NULL);
			if (use_frame_rate)
				gst_structure_set (structure,
						   "framerate", GST_TYPE_FRACTION_RANGE,
						   min_frame_rate_numerator, min_frame_rate_denominator,
						   max_frame_rate_numerator, max_frame_rate_denominator,
						   NULL);
			gst_caps_append_structure (caps, structure);
		}
	}

	g_free (pixel_formats);

	return caps;
}

static GstCaps *
gst_aravis_get_caps (GstBaseSrc * src, GstCaps * filter)
{
	GstAravis* gst_aravis = GST_ARAVIS(src);
	GstCaps *caps;

	GST_OBJECT_LOCK (gst_aravis);
	if (gst_aravis->all_caps != NULL)
		caps = gst_caps_copy (gst_aravis->all_caps);
	else
		caps = gst_caps_new_any ();
	GST_OBJECT_UNLOCK (gst_aravis);

	GST_LOG_OBJECT (gst_aravis, "Available caps = %" GST_PTR_FORMAT, caps);

	return caps;
}

static void
gst_aravis_clear_chunks (GstAravis *gst_aravis)
{
	g_clear_object (&gst_aravis->chunk_parser);
	g_clear_pointer (&gst_aravis->chunk_names, g_strfreev);
	g_clear_pointer (&gst_aravis->chunk_features, g_strfreev);
	g_clear_pointer (&gst_aravis->chunk_types, g_free);
}

/* "chunks", step 1, before "features": enable the chunks on the camera
 * (chunks-configure). arv_camera_set_chunks also disables every other chunk;
 * "features" is applied afterwards, so a camera that needs a special
 * sequence can complete or override it there. Called with the object lock
 * held. */
static void
gst_aravis_enable_chunks (GstAravis *gst_aravis, GError **error)
{
#if GST_CHECK_VERSION(1, 20, 0)
	if (gst_aravis->chunks == NULL || gst_aravis->chunks[0] == '\0' || !gst_aravis->chunks_configure)
		return;	/* chunk mode left as configured (camera, "features") */
	arv_camera_set_chunks (gst_aravis->camera, gst_aravis->chunks, error);
#endif
}

/* "chunks", step 2, after "features": the parser and the value type of each
 * chunk, from the camera's GenICam nodes. Called with the object lock held,
 * before the payload size is read (chunks enlarge it). */
static void
gst_aravis_prepare_chunks (GstAravis *gst_aravis)
{
	ArvDevice *device = arv_camera_get_device (gst_aravis->camera);
	guint i, n;

	gst_aravis_clear_chunks (gst_aravis);
	if (gst_aravis->chunks == NULL || gst_aravis->chunks[0] == '\0')
		return;

#if GST_CHECK_VERSION(1, 20, 0)
	gst_aravis->chunk_parser = arv_camera_create_chunk_parser (gst_aravis->camera);
	gst_aravis->chunk_names = g_strsplit_set (gst_aravis->chunks, " ,:;", -1);
	n = g_strv_length (gst_aravis->chunk_names);
	gst_aravis->chunk_features = g_new0 (char *, n + 1);
	gst_aravis->chunk_types = g_new0 (GType, n);

	for (i = 0; i < n; i++) {
		const char *name = gst_aravis->chunk_names[i];
		ArvGcNode *node;

		gst_aravis->chunk_features[i] = g_strconcat ("Chunk", name, NULL);
		node = name[0] != '\0' ? arv_device_get_feature (device, gst_aravis->chunk_features[i]) : NULL;
		/* Enumerations also implement the integer interface: their entry
		 * name is more useful than the value. */
		if (ARV_IS_GC_ENUMERATION (node))
			gst_aravis->chunk_types[i] = G_TYPE_STRING;
		else if (ARV_IS_GC_BOOLEAN (node))
			gst_aravis->chunk_types[i] = G_TYPE_BOOLEAN;
		else if (ARV_IS_GC_FLOAT (node))
			gst_aravis->chunk_types[i] = G_TYPE_DOUBLE;
		else if (ARV_IS_GC_INTEGER (node))
			gst_aravis->chunk_types[i] = G_TYPE_INT64;
		else if (ARV_IS_GC_STRING (node))
			gst_aravis->chunk_types[i] = G_TYPE_STRING;
		else
			gst_aravis->chunk_types[i] = G_TYPE_INVALID;

		if (name[0] != '\0' && gst_aravis->chunk_types[i] == G_TYPE_INVALID)
			GST_WARNING_OBJECT (gst_aravis, "Chunk '%s': no feature '%s' of a supported type, not attached",
					    name, gst_aravis->chunk_features[i]);
		else if (name[0] != '\0')
			GST_DEBUG_OBJECT (gst_aravis, "Chunk '%s' as %s", name,
					  g_type_name (gst_aravis->chunk_types[i]));
	}
#else
	GST_WARNING_OBJECT (gst_aravis, "chunks needs GStreamer >= 1.20 (GstCustomMeta): ignored");
#endif
}

/* The chunk values of arv_buffer as a GstCustomMeta on buffer. Called with the
 * object lock held. */
static void
gst_aravis_add_chunk_meta (GstAravis *gst_aravis, ArvBuffer *arv_buffer, GstBuffer *buffer)
{
#if GST_CHECK_VERSION(1, 20, 0)
	GstCustomMeta *meta;
	GstStructure *values;
	guint i;

	if (gst_aravis->chunk_parser == NULL || !arv_buffer_has_chunks (arv_buffer))
		return;

	meta = gst_buffer_add_custom_meta (buffer, GST_ARAVIS_CHUNK_META_NAME);
	if (meta == NULL)
		return;
	values = gst_custom_meta_get_structure (meta);

	for (i = 0; gst_aravis->chunk_features[i] != NULL; i++) {
		const char *name = gst_aravis->chunk_names[i];
		const char *feature = gst_aravis->chunk_features[i];
		ArvChunkParser *parser = gst_aravis->chunk_parser;
		GError *error = NULL;

		switch (gst_aravis->chunk_types[i]) {
			case G_TYPE_DOUBLE: {
				double v = arv_chunk_parser_get_float_value (parser, arv_buffer, feature, &error);
				if (error == NULL)
					gst_structure_set (values, name, G_TYPE_DOUBLE, v, NULL);
				break;
			}
			case G_TYPE_INT64: {
				gint64 v = arv_chunk_parser_get_integer_value (parser, arv_buffer, feature, &error);
				if (error == NULL)
					gst_structure_set (values, name, G_TYPE_INT64, v, NULL);
				break;
			}
			case G_TYPE_BOOLEAN: {
				gboolean v = arv_chunk_parser_get_boolean_value (parser, arv_buffer, feature, &error);
				if (error == NULL)
					gst_structure_set (values, name, G_TYPE_BOOLEAN, v, NULL);
				break;
			}
			case G_TYPE_STRING: {
				const char *v = arv_chunk_parser_get_string_value (parser, arv_buffer, feature, &error);
				if (error == NULL && v != NULL)
					gst_structure_set (values, name, G_TYPE_STRING, v, NULL);
				break;
			}
			default:
				break;
		}
		if (error != NULL) {
			GST_DEBUG_OBJECT (gst_aravis, "Chunk '%s': %s", name, error->message);
			g_clear_error (&error);
		}
	}
#endif
}

/*
 * Several pixel formats have the same caps (e.g. YUY2: YUV422_YUYV_Packed, YCbCr422_8_Packed), and
 * arv_pixel_format_from_gst_caps() returns the first one, whether the camera supports it or not. When the camera does
 * not support it, use an available pixel format of the camera with the same caps instead.
 */
static ArvPixelFormat
gst_aravis_select_available_pixel_format (GstAravis *gst_aravis, ArvPixelFormat pixel_format)
{
	gint64 *pixel_formats;
	unsigned int n_pixel_formats = 0, i;
	const char *caps_string;
	ArvPixelFormat selected = pixel_format;

	pixel_formats = arv_camera_dup_available_pixel_formats (gst_aravis->camera, &n_pixel_formats, NULL);
	if (pixel_formats == NULL)
		return pixel_format;

	for (i = 0; i < n_pixel_formats; i++) {
		if ((ArvPixelFormat) pixel_formats[i] == pixel_format) {
			g_free (pixel_formats);
			return pixel_format;
		}
	}

	caps_string = arv_pixel_format_to_gst_caps_string (pixel_format);
	for (i = 0; caps_string != NULL && i < n_pixel_formats; i++) {
		const char *available_caps_string = arv_pixel_format_to_gst_caps_string ((ArvPixelFormat) pixel_formats[i]);

		if (g_strcmp0 (caps_string, available_caps_string) == 0) {
			selected = (ArvPixelFormat) pixel_formats[i];
			GST_INFO_OBJECT (gst_aravis, "Pixel format 0x%08x is not available, using 0x%08x with the same caps",
					 pixel_format, selected);
			break;
		}
	}

	g_free (pixel_formats);

	return selected;
}

static gboolean
gst_aravis_set_caps (GstBaseSrc *src, GstCaps *caps)
{
	GError *error = NULL;
	GstAravis* gst_aravis = GST_ARAVIS(src);
	GstStructure *structure;
	ArvPixelFormat pixel_format;
	gint height, width;
	gint current_height, current_width;
	int depth = 0, bpp = 0;
	const GValue *frame_rate = NULL;
	const char *format_string;
	unsigned int i;
	ArvStream *orig_stream = NULL;
	gboolean result = FALSE;
	gboolean is_frame_rate_available;
	gboolean is_gain_available;
	gboolean is_gain_auto_available;
	gboolean is_exposure_time_available;
	gboolean is_exposure_auto_available;

	GST_LOG_OBJECT (gst_aravis, "Requested caps = %" GST_PTR_FORMAT, caps);

	structure = gst_caps_get_structure (caps, 0);

	GST_OBJECT_LOCK (gst_aravis);
	arv_camera_get_region (gst_aravis->camera, NULL, NULL, &current_width, &current_height, &error);
	if (error)
		goto errored;

        width = current_width;
        height = current_height;

	is_frame_rate_available = gst_aravis_uses_fixed_timing (gst_aravis) &&
				  arv_camera_is_frame_rate_available (gst_aravis->camera, NULL);
	is_gain_available = arv_camera_is_gain_available (gst_aravis->camera, NULL);
	is_gain_auto_available = arv_camera_is_gain_auto_available (gst_aravis->camera, NULL);
	is_exposure_time_available = arv_camera_is_exposure_time_available (gst_aravis->camera, NULL);
	is_exposure_auto_available = arv_camera_is_exposure_auto_available (gst_aravis->camera, NULL);

	gst_structure_get_int (structure, "width", &width);
	gst_structure_get_int (structure, "height", &height);
	gst_structure_get_int (structure, "depth", &depth);
	gst_structure_get_int (structure, "bpp", &bpp);
	if (is_frame_rate_available)
		frame_rate = gst_structure_get_value (structure, "framerate");
	format_string = gst_structure_get_string (structure, "format");

	pixel_format = arv_pixel_format_from_gst_caps (gst_structure_get_name (structure), format_string, bpp, depth);
	if (pixel_format)
		pixel_format = gst_aravis_select_available_pixel_format (gst_aravis, pixel_format);

	if (!pixel_format) {
		GST_ERROR_OBJECT (src, "did not find matching pixel_format");
		goto failed;
	}

	arv_camera_stop_acquisition (gst_aravis->camera, &error);

	orig_stream = g_steal_pointer (&gst_aravis->stream);

	if (!error) arv_camera_set_pixel_format (gst_aravis->camera, pixel_format, &error);
	if (!error) arv_camera_set_binning (gst_aravis->camera, gst_aravis->h_binning, gst_aravis->v_binning, &error);
	if (!error) {
                if (width != current_width || height != current_height)
                        arv_camera_set_region (gst_aravis->camera,
                                               gst_aravis->offset_x, gst_aravis->offset_y,
                                               width, height, &error);
                else
                        arv_camera_set_region (gst_aravis->camera,
                                               gst_aravis->offset_x, gst_aravis->offset_y,
                                               -1, -1, &error);
        }

	if (!error && arv_camera_is_gv_device (gst_aravis->camera)) {
		if (gst_aravis->packet_delay >= 0) {
			gint64 delay = 0;
			arv_camera_gv_set_packet_delay (gst_aravis->camera, gst_aravis->packet_delay, &error);
			if (!error) delay = arv_camera_gv_get_packet_delay (gst_aravis->camera, &error);
			if (!error && delay != gst_aravis->packet_delay)
				GST_WARNING_OBJECT (gst_aravis, "Packet delay is %" G_GINT64_FORMAT " ns instead of %" G_GINT64_FORMAT,
					delay, gst_aravis->packet_delay);
		}
		if (!error && gst_aravis->packet_size > 0)
			arv_camera_gv_set_packet_size (gst_aravis->camera, gst_aravis->packet_size, &error);
		if (!error && gst_aravis->auto_packet_size)
			arv_camera_gv_auto_packet_size (gst_aravis->camera, &error);
	}

	if (!error && frame_rate != NULL) {

		gst_aravis->frame_rate = (double) gst_value_get_fraction_numerator (frame_rate) /
			(double) gst_value_get_fraction_denominator (frame_rate);

		GST_DEBUG_OBJECT (gst_aravis, "Frame rate = %g Hz", gst_aravis->frame_rate);
		arv_camera_set_frame_rate (gst_aravis->camera, gst_aravis->frame_rate, &error);

		if (gst_aravis->frame_rate > 0.0)
			gst_aravis->buffer_timeout_us = MAX (GST_ARAVIS_BUFFER_TIMEOUT_DEFAULT,
                                                 3e6 / gst_aravis->frame_rate);
		else
			gst_aravis->buffer_timeout_us = GST_ARAVIS_BUFFER_TIMEOUT_DEFAULT;
	} else
		gst_aravis->buffer_timeout_us = GST_ARAVIS_BUFFER_TIMEOUT_DEFAULT;

	GST_DEBUG_OBJECT (gst_aravis, "Buffer timeout = %" G_GUINT64_FORMAT " µs", gst_aravis->buffer_timeout_us);

	if (is_frame_rate_available)
		GST_DEBUG_OBJECT (gst_aravis, "Actual frame rate = %g Hz",
				  arv_camera_get_frame_rate (gst_aravis->camera, NULL));

	if (is_gain_auto_available && !error && gst_aravis->gain_auto_set) {
		arv_camera_set_gain_auto (gst_aravis->camera, gst_aravis->gain_auto, &error);
		GST_DEBUG_OBJECT (gst_aravis, "Auto Gain = %s", arv_auto_to_string(gst_aravis->gain_auto));
	}
	if (is_gain_available && gst_aravis->gain_auto == ARV_AUTO_OFF) {
		if (gst_aravis->gain >= 0) {
			GST_DEBUG_OBJECT (gst_aravis, "Gain = %g", gst_aravis->gain);
			if (is_gain_auto_available && !error && !gst_aravis->gain_auto_set)
				arv_camera_set_gain_auto (gst_aravis->camera, ARV_AUTO_OFF, &error);
			if (!error) arv_camera_set_gain (gst_aravis->camera, gst_aravis->gain, &error);
		}
		GST_DEBUG_OBJECT (gst_aravis, "Actual gain = %g", arv_camera_get_gain (gst_aravis->camera, NULL));
	}

	if (is_exposure_auto_available && !error && gst_aravis->exposure_auto_set) {
		arv_camera_set_exposure_time_auto (gst_aravis->camera, gst_aravis->exposure_auto, &error);
		GST_DEBUG_OBJECT (gst_aravis, "Auto Exposure = %s", arv_auto_to_string(gst_aravis->exposure_auto));
	}
	if (is_exposure_time_available && gst_aravis->exposure_auto == ARV_AUTO_OFF) {
		if (gst_aravis->exposure_time_us > 0.0) {
			GST_DEBUG_OBJECT (gst_aravis, "Exposure = %g µs", gst_aravis->exposure_time_us);
			if (is_exposure_auto_available && !error && !gst_aravis->exposure_auto_set)
				arv_camera_set_exposure_time_auto (gst_aravis->camera, ARV_AUTO_OFF, &error);
			if (!error) arv_camera_set_exposure_time (gst_aravis->camera, gst_aravis->exposure_time_us, &error);
		}
		GST_DEBUG_OBJECT (gst_aravis, "Actual exposure = %g µs", arv_camera_get_exposure_time (gst_aravis->camera, NULL));
	}

	if (!error) gst_aravis_enable_chunks (gst_aravis, &error);
	if (!error) arv_device_set_features_from_string (arv_camera_get_device (gst_aravis->camera), gst_aravis->features, &error);
	if (!error) gst_aravis_prepare_chunks (gst_aravis);

	if (!error) gst_aravis->payload = arv_camera_get_payload (gst_aravis->camera, &error);
	if (!error) gst_aravis->stream = arv_camera_create_stream (gst_aravis->camera, NULL, NULL, NULL, &error);
	if (error)
		goto errored;

	if (ARV_IS_GV_STREAM (gst_aravis->stream)) {
		if (gst_aravis->packet_resend)
			g_object_set (gst_aravis->stream, "packet-resend", ARV_GV_STREAM_PACKET_RESEND_ALWAYS, NULL);
		else
			g_object_set (gst_aravis->stream, "packet-resend", ARV_GV_STREAM_PACKET_RESEND_NEVER, NULL);
	}

	for (i = 0; i < gst_aravis->num_arv_buffers; i++)
		arv_stream_push_buffer (gst_aravis->stream,
					arv_buffer_new (gst_aravis->payload, NULL));

	GST_LOG_OBJECT (gst_aravis, "Start acquisition");
	arv_camera_start_acquisition (gst_aravis->camera, &error);

	gst_aravis->last_pts = GST_CLOCK_TIME_NONE;
	gst_aravis->last_timestamp = 0;

	if (error)
		goto errored;

	GST_OBJECT_UNLOCK (gst_aravis);

	g_object_notify_by_pspec (G_OBJECT (gst_aravis), properties[PROP_STREAM]);

	result = TRUE;
	goto unref;

errored:
	GST_OBJECT_UNLOCK (gst_aravis);
	GST_ELEMENT_ERROR (gst_aravis, RESOURCE, WRITE,
		(_("Could not set caps on camera \"%s\": %s"),
			gst_aravis->camera_name ? gst_aravis->camera_name : "",
			error->message),
		(NULL));
	g_error_free (error);
	goto unref;

failed:
	GST_OBJECT_UNLOCK (gst_aravis);
unref:
	if (orig_stream != NULL)
		g_object_unref (orig_stream);
	return result;
}

static void
gst_aravis_software_trigger (GstAravis *src) {
	GST_OBJECT_LOCK (src);
        if (ARV_IS_CAMERA (src->camera)) {
                arv_camera_software_trigger(src->camera, NULL);
        }
	GST_OBJECT_UNLOCK (src);
}

static gboolean
gst_aravis_set_features (GstAravis *src, const char *features)
{
	GError *error = NULL;
	gboolean success = FALSE;

	g_return_val_if_fail (features != NULL, FALSE);

	GST_OBJECT_LOCK (src);
	if (ARV_IS_CAMERA (src->camera)) {
		arv_device_set_features_from_string (arv_camera_get_device (src->camera), features, &error);
		success = (error == NULL);
	}
	GST_OBJECT_UNLOCK (src);

	if (error != NULL) {
		GST_WARNING_OBJECT (src, "Could not set features '%s' (%s)", features, error->message);
                g_clear_error (&error);
        }

	return success;
}

static gboolean
gst_aravis_set_boolean_feature (GstAravis *src, const char *feature, gboolean value)
{
	GError *error = NULL;
	gboolean success = FALSE;

	g_return_val_if_fail (feature != NULL, FALSE);

	GST_OBJECT_LOCK (src);
	if (ARV_IS_CAMERA (src->camera)) {
		arv_device_set_boolean_feature_value (arv_camera_get_device (src->camera), feature, value, &error);
		success = (error == NULL);
	}
	GST_OBJECT_UNLOCK (src);

	if (error != NULL) {
		GST_WARNING_OBJECT (src, "Could not set boolean feature '%s' (%s)", feature, error->message);
                g_clear_error (&error);
        }

	return success;
}

static gboolean
gst_aravis_set_integer_feature (GstAravis *src, const char *feature, gint64 value)
{
	GError *error = NULL;
	gboolean success = FALSE;

	g_return_val_if_fail (feature != NULL, FALSE);

	GST_OBJECT_LOCK (src);
	if (ARV_IS_CAMERA (src->camera)) {
		arv_device_set_integer_feature_value (arv_camera_get_device (src->camera), feature, value, &error);
		success = (error == NULL);
	}
	GST_OBJECT_UNLOCK (src);

	if (error != NULL) {
		GST_WARNING_OBJECT (src, "Could not set integer feature '%s' (%s)", feature, error->message);
                g_clear_error (&error);
        }

	return success;
}

static gboolean
gst_aravis_set_float_feature (GstAravis *src, const char *feature, double value)
{
	GError *error = NULL;
	gboolean success = FALSE;

	g_return_val_if_fail (feature != NULL, FALSE);

	GST_OBJECT_LOCK (src);
	if (ARV_IS_CAMERA (src->camera)) {
		arv_device_set_float_feature_value (arv_camera_get_device (src->camera), feature, value, &error);
		success = (error == NULL);
	}
	GST_OBJECT_UNLOCK (src);

	if (error != NULL) {
		GST_WARNING_OBJECT (src, "Could not set float feature '%s' (%s)", feature, error->message);
                g_clear_error (&error);
        }

	return success;
}

static gboolean
gst_aravis_init_camera (GstAravis *gst_aravis, gboolean *notify, GError **error)
{
	GError *local_error = NULL;

	if (gst_aravis->camera != NULL) {
		g_object_unref (gst_aravis->camera);
		if (notify != NULL)
                        *notify = TRUE;
        } else
                if (notify != NULL)
                        *notify = FALSE;

	gst_aravis->camera = arv_camera_new (gst_aravis->camera_name, &local_error);

	if (!local_error) arv_camera_get_region (gst_aravis->camera, &gst_aravis->offset_x,
                                                 &gst_aravis->offset_y, NULL, NULL, &local_error);
	if (!local_error) gst_aravis->payload = 0;
	if (!local_error && arv_camera_is_uv_device (gst_aravis->camera))
                arv_camera_uv_set_usb_mode (gst_aravis->camera, gst_aravis->usb_mode);
	if (!local_error && gst_aravis->trigger_source != NULL)
		arv_camera_set_trigger (gst_aravis->camera, gst_aravis->trigger_source, &local_error);

	if (local_error) {
		g_clear_object (&gst_aravis->camera);
		g_propagate_error (error, local_error);
		return FALSE;
	}

        if (notify != NULL)
                *notify = TRUE;

	return TRUE;
}

static void
gst_aravis_init_error (GstAravis *gst_aravis, GError *error)
{
	if (error->domain == ARV_DEVICE_ERROR && error->code == ARV_DEVICE_ERROR_NOT_FOUND) {
		GST_ELEMENT_ERROR (gst_aravis, RESOURCE, NOT_FOUND,
			(_("Could not find camera \"%s\": %s"),
			 gst_aravis->camera_name ? gst_aravis->camera_name : "",
			 error->message),
			(NULL));
	} else {
		GST_ELEMENT_ERROR (gst_aravis, RESOURCE, READ,
			(_("Could not read camera \"%s\": %s"),
			 gst_aravis->camera_name ? gst_aravis->camera_name : "",
			 error->message),
			(NULL));
	}

	g_error_free (error);
}

static gboolean
gst_aravis_start (GstBaseSrc *src)
{
	GError *error = NULL;
	gboolean result = TRUE;
	gboolean notify = FALSE;
	GstAravis* gst_aravis = GST_ARAVIS(src);

        if (gst_aravis->camera_name != NULL)
                GST_LOG_OBJECT (gst_aravis, "Open camera '%s'", gst_aravis->camera_name);
        else
                GST_LOG_OBJECT (gst_aravis, "Open first available camera");

	GST_OBJECT_LOCK (gst_aravis);
	if (gst_aravis->camera == NULL)
		result = gst_aravis_init_camera (gst_aravis, &notify, &error);

	if (result) gst_aravis->all_caps = gst_aravis_get_all_camera_caps (gst_aravis, &error);
	GST_OBJECT_UNLOCK (gst_aravis);

	if (notify)
                g_object_notify_by_pspec (G_OBJECT (gst_aravis), properties[PROP_CAMERA]);

	if (error)
                gst_aravis_init_error (gst_aravis, error);

	return result;
}


static gboolean
gst_aravis_stop( GstBaseSrc * src )
{
	GError *error = NULL;
	GstAravis* gst_aravis = GST_ARAVIS(src);
	ArvCamera *camera;
	ArvStream *stream;
	GstCaps *all_caps;

	GST_OBJECT_LOCK (gst_aravis);
	arv_camera_stop_acquisition (gst_aravis->camera, &error);
	camera = g_steal_pointer (&gst_aravis->camera);
	stream = g_steal_pointer (&gst_aravis->stream);
	all_caps = g_steal_pointer (&gst_aravis->all_caps);
	gst_aravis_clear_chunks (gst_aravis);
	GST_OBJECT_UNLOCK (gst_aravis);

	if (stream != NULL)
		g_object_unref (stream);
	if (camera != NULL)
		g_object_unref (camera);
	if (all_caps != NULL)
		gst_caps_unref (all_caps);

	GST_DEBUG_OBJECT (gst_aravis, "Stop acquisition");
	if (error) {
		// GigEVision write_register timeout is common if
		// stopping due to lost camera
		GST_ERROR_OBJECT (src, "Acquisition stop error: %s", error->message);
		g_error_free (error);
	}

	return TRUE;
}

/* Reference caps for the optional capture-time meta. The device timestamp is
 * nanoseconds on the PTP timescale when the device is PTP-synchronized (IEEE
 * 1588), matching the timestamp/x-ptp convention of rtpjitterbuffer. */
static GstStaticCaps ptp_reference_timestamp_caps = GST_STATIC_CAPS ("timestamp/x-ptp");

static GstFlowReturn
gst_aravis_create (GstPushSrc * push_src, GstBuffer ** buffer)
{
	GstAravis *gst_aravis;
        ArvStream *stream;
	int arv_row_stride;
	int width, height;
	char *buffer_data;
	size_t buffer_size;
	guint64 timestamp_ns;
        guint64 received_ns;
        GstClock *clock;
        GstClockTime base_time;
        GstClockTime now;
        GstClockTime pts = GST_CLOCK_TIME_NONE;
        gint64 delay;
        guint64 buffer_timeout_us;
        guint64 remaining_timeout_us;
	gboolean base_src_does_timestamp;
        GstAravisTimeoutPolicy timeout_policy;
        GstAravisTimingMode timing_mode;
	ArvBuffer *arv_buffer = NULL;
	ArvBuffer *chunk_source;

	gst_aravis = GST_ARAVIS (push_src);
	base_src_does_timestamp = gst_base_src_get_do_timestamp(GST_BASE_SRC(push_src));

	GST_OBJECT_LOCK (gst_aravis);
        stream = gst_aravis->stream != NULL ? g_object_ref (gst_aravis->stream) : NULL;
        timeout_policy = gst_aravis->timeout_policy;
        timing_mode = gst_aravis->timing_mode;
        buffer_timeout_us = gst_aravis->buffer_timeout_us;
        GST_OBJECT_UNLOCK (gst_aravis);

        if (stream == NULL)
                goto error;

        remaining_timeout_us = buffer_timeout_us;

        while (TRUE) {
                guint64 timeout_us;
                ArvBufferStatus status;

                if (arv_buffer != NULL) {
                        arv_stream_push_buffer (stream, arv_buffer);
                        arv_buffer = NULL;
                }

                if (g_atomic_int_get (&gst_aravis->unlock_requested)) {
                        g_clear_object (&stream);
                        return GST_FLOW_FLUSHING;
                }

                timeout_us = MIN (remaining_timeout_us, (guint64) GST_ARAVIS_WAIT_TIMEOUT_CHUNK_US);
                arv_buffer = arv_stream_timeout_pop_buffer (stream, timeout_us);

                if (arv_buffer == NULL) {
                        if (timeout_policy == GST_ARAVIS_TIMEOUT_POLICY_WAIT)
                                continue;

                        if (remaining_timeout_us <= timeout_us)
                                break;

                        remaining_timeout_us -= timeout_us;
                        continue;
                }

                remaining_timeout_us = buffer_timeout_us;

                status = arv_buffer_get_status (arv_buffer);
                if (status != ARV_BUFFER_STATUS_SUCCESS)
                        continue;

                break;
        }

	if (arv_buffer == NULL)
		goto error;
	chunk_source = arv_buffer;	/* alive until the end of create: held downstream or pushed back last */

	buffer_data = (char *) arv_buffer_get_data (arv_buffer, &buffer_size);
	arv_buffer_get_image_region (arv_buffer, NULL, NULL, &width, &height);
	arv_row_stride = width * ARV_PIXEL_FORMAT_BIT_PER_PIXEL (arv_buffer_get_image_pixel_format (arv_buffer)) / 8;
	timestamp_ns = arv_buffer_get_timestamp (arv_buffer);
	received_ns = arv_buffer_get_system_timestamp (arv_buffer);

	/* Gstreamer requires row stride to be a multiple of 4 */
	if ((arv_row_stride & 0x3) != 0) {
		int gst_row_stride;
		size_t size;
		char *data;
		int i;

		gst_row_stride = (arv_row_stride & ~(0x3)) + 4;

		size = height * gst_row_stride;
		data = g_malloc (size);

		for (i = 0; i < height; i++)
			memcpy (data + i * gst_row_stride, buffer_data + i * arv_row_stride, arv_row_stride);

		*buffer = gst_buffer_new_wrapped (data, size);
        } else {
                GstAravisBufferData *data = g_new0 (GstAravisBufferData, 1);

                g_weak_ref_init (&data->stream_weak_ref, stream);
                data->arv_buffer = g_steal_pointer (&arv_buffer);

                *buffer = gst_buffer_new_wrapped_full (GST_MEMORY_FLAG_READONLY,
                                                       buffer_data, buffer_size, 0, buffer_size,
                                                       data, gst_aravis_buffer_data_free);
        }

	if (!base_src_does_timestamp) {
		/* The PTS is the running time when the frame's first packet arrived
		 * (the buffer's system timestamp, host monotonic time): the clock's
		 * running time now minus how long ago that was, as v4l2src does with
		 * its driver timestamps. This works with any pipeline clock. Without a
		 * usable receive time: now. */
		clock = gst_element_get_clock (GST_ELEMENT_CAST (gst_aravis));
		if (clock != NULL) {
			base_time = gst_element_get_base_time (GST_ELEMENT_CAST (gst_aravis));
			now = gst_clock_get_time (clock);
			delay = 0;

			if (received_ns != 0) {
				delay = g_get_monotonic_time () * 1000 - (gint64) received_ns;
				if (delay < 0 || delay > 10 * (gint64) GST_SECOND)
					delay = 0;	/* not on the host's monotonic time */
			}
			pts = now > base_time ? now - base_time : 0;
			pts = pts > (GstClockTime) delay ? pts - delay : 0;
			gst_object_unref (clock);
		}

		GST_OBJECT_LOCK (gst_aravis);
		if (GST_CLOCK_TIME_IS_VALID (pts)) {
			if (GST_CLOCK_TIME_IS_VALID (gst_aravis->last_pts) && pts < gst_aravis->last_pts)
				pts = gst_aravis->last_pts;
			gst_aravis->last_pts = pts;
		}
		GST_BUFFER_PTS (*buffer) = pts;
		if (gst_aravis->last_timestamp != 0 && timestamp_ns > gst_aravis->last_timestamp)
			GST_BUFFER_DURATION (*buffer) = timestamp_ns - gst_aravis->last_timestamp;
		gst_aravis->last_timestamp = timestamp_ns;
		GST_OBJECT_UNLOCK (gst_aravis);
	}

	/* Optionally expose the device timestamp, which the PTS (host receive
	 * time in running time) does not carry. A zero timestamp means the device
	 * did not provide one. */
        GST_OBJECT_LOCK (gst_aravis);
	if (gst_aravis->add_reference_timestamp_meta && timestamp_ns != 0) {
		GstCaps *reference = gst_static_caps_get (&ptp_reference_timestamp_caps);

		gst_buffer_add_reference_timestamp_meta (*buffer, reference,
				timestamp_ns, GST_CLOCK_TIME_NONE);
		gst_caps_unref (reference);
	}
        GST_OBJECT_UNLOCK (gst_aravis);

	gst_aravis_add_chunk_meta (gst_aravis, chunk_source, *buffer);

        if (arv_buffer != NULL)
                arv_stream_push_buffer (stream, arv_buffer);
        g_object_unref (stream);

	return GST_FLOW_OK;

error:
        GST_ERROR_OBJECT (gst_aravis,
                          "Failed to retrieve a valid buffer: timeout-policy=%d timing-mode=%d buffer-timeout=%" G_GUINT64_FORMAT,
                          timeout_policy,
                          timing_mode,
                          buffer_timeout_us);

        g_clear_object (&stream);

	return GST_FLOW_ERROR;
}

static gboolean
gst_aravis_unlock (GstBaseSrc *src)
{
        GstAravis *gst_aravis = GST_ARAVIS (src);

        g_atomic_int_set (&gst_aravis->unlock_requested, TRUE);

        return TRUE;
}

static gboolean
gst_aravis_unlock_stop (GstBaseSrc *src)
{
        GstAravis *gst_aravis = GST_ARAVIS (src);

        g_atomic_int_set (&gst_aravis->unlock_requested, FALSE);

        return TRUE;
}

static GstCaps *
gst_aravis_fixate_caps (GstBaseSrc * bsrc, GstCaps * caps)
{
	GError *error = NULL;
	GstAravis *gst_aravis = GST_ARAVIS (bsrc);
	GstStructure *structure;
	gint width;
	gint height;
	double frame_rate = 0.0;
	gboolean use_frame_rate;

	g_return_val_if_fail (GST_IS_ARAVIS (bsrc), NULL);

	GST_OBJECT_LOCK (gst_aravis);

	arv_camera_get_region (gst_aravis->camera, NULL, NULL, &width, &height, &error);
	use_frame_rate = gst_aravis_uses_fixed_timing (gst_aravis) &&
			 arv_camera_is_frame_rate_available (gst_aravis->camera, NULL);

	if (use_frame_rate)
		if (!error) frame_rate = arv_camera_get_frame_rate (gst_aravis->camera, &error);

	GST_OBJECT_UNLOCK (gst_aravis);
	if (error) {
		GST_ELEMENT_ERROR (gst_aravis, RESOURCE, READ,
			(_("Could not read camera \"%s\": %s"),
			 gst_aravis->camera_name ? gst_aravis->camera_name : "",
			 error->message),
			(NULL));
		g_error_free (error);
	} else {
		structure = gst_caps_get_structure (caps, 0);

		gst_structure_fixate_field_nearest_int (structure, "width", width);
		gst_structure_fixate_field_nearest_int (structure, "height", height);
		if (use_frame_rate)
			gst_structure_fixate_field_nearest_fraction (structure, "framerate",
								     (double) (0.5 + frame_rate), 1);

		GST_LOG_OBJECT (gst_aravis, "Fixate caps");
	}

	return GST_BASE_SRC_CLASS(gst_aravis_parent_class)->fixate(bsrc, caps);
}

static void
gst_aravis_init (GstAravis *gst_aravis)
{
	gst_base_src_set_live (GST_BASE_SRC (gst_aravis), TRUE);
	gst_base_src_set_format (GST_BASE_SRC (gst_aravis), GST_FORMAT_TIME);

	gst_aravis->camera_name = NULL;

	gst_aravis->gain = -1;
	gst_aravis->gain_auto = ARV_AUTO_OFF;
	gst_aravis->gain_auto_set = FALSE;
	gst_aravis->exposure_time_us = -1;
	gst_aravis->exposure_auto = ARV_AUTO_OFF;
	gst_aravis->exposure_auto_set = FALSE;
	gst_aravis->gamma = 1;
	gst_aravis->offset_x = 0;
	gst_aravis->offset_y = 0;
	gst_aravis->h_binning = -1;
	gst_aravis->v_binning = -1;
	gst_aravis->packet_delay = -1;
	gst_aravis->packet_size = -1;
	gst_aravis->auto_packet_size = FALSE;
        gst_aravis->packet_resend = TRUE;
	gst_aravis->num_arv_buffers = GST_ARAVIS_DEFAULT_N_BUFFERS;
	gst_aravis->chunks_configure = TRUE;
	gst_aravis->payload = 0;
	gst_aravis->usb_mode = ARV_UV_USB_MODE_DEFAULT;

	gst_aravis->buffer_timeout_us = GST_ARAVIS_BUFFER_TIMEOUT_DEFAULT;
	gst_aravis->frame_rate = 0.0;
	gst_aravis->timeout_policy = GST_ARAVIS_TIMEOUT_POLICY_ERROR;
	gst_aravis->timing_mode = GST_ARAVIS_TIMING_MODE_FIXED;
	gst_aravis->unlock_requested = FALSE;

	gst_aravis->trigger_source = NULL;
	gst_aravis->add_reference_timestamp_meta = FALSE;

	gst_aravis->camera = NULL;
	gst_aravis->stream = NULL;

	gst_aravis->all_caps = NULL;
}

static void
gst_aravis_finalize (GObject * object)
{
	GstAravis *gst_aravis = GST_ARAVIS (object);
	ArvCamera *camera;
	ArvStream *stream;
	GstCaps *all_caps;

	GST_OBJECT_LOCK (gst_aravis);
	camera = g_steal_pointer (&gst_aravis->camera);
	stream = g_steal_pointer (&gst_aravis->stream);
	all_caps = g_steal_pointer (&gst_aravis->all_caps);
	g_clear_pointer (&gst_aravis->camera_name, g_free);
	g_clear_pointer (&gst_aravis->features, g_free);
	g_clear_pointer (&gst_aravis->chunks, g_free);
	gst_aravis_clear_chunks (gst_aravis);
        g_clear_pointer (&gst_aravis->trigger_source, g_free);
	GST_OBJECT_UNLOCK (gst_aravis);

	if (camera != NULL)
		g_object_unref (camera);
	if (stream != NULL)
		g_object_unref (stream);
	if (all_caps != NULL)
		gst_caps_unref (all_caps);

	G_OBJECT_CLASS (gst_aravis_parent_class)->finalize (object);
}

static void
gst_aravis_set_property (GObject * object, guint prop_id,
			 const GValue * value, GParamSpec * pspec)
{
	GError *error = NULL;
	GstAravis *gst_aravis = GST_ARAVIS (object);

	GST_DEBUG_OBJECT (gst_aravis, "setting property %s", pspec->name);

	switch (prop_id) {
		gboolean notify;
		case PROP_CAMERA_NAME:
                        notify= FALSE;
			GST_OBJECT_LOCK (gst_aravis);
			/* check if we are currently active
			   prevent setting camera and other values to something not representing the active camera */
			if (gst_aravis->stream == NULL) {
				g_free (gst_aravis->camera_name);
				gst_aravis->camera_name = g_strdup (g_value_get_string (value));
				gst_aravis_init_camera (gst_aravis, &notify, &error);
			}

			GST_LOG_OBJECT (gst_aravis, "Set camera name to %s", gst_aravis->camera_name);
			GST_OBJECT_UNLOCK (gst_aravis);
			if (error)
                                gst_aravis_init_error (gst_aravis, error);
			if (notify)
				g_object_notify_by_pspec (G_OBJECT (gst_aravis), properties[PROP_CAMERA]);
			break;
		case PROP_GAIN:
			GST_OBJECT_LOCK (gst_aravis);
			gst_aravis->gain = g_value_get_double (value);
			if (gst_aravis->camera != NULL && arv_camera_is_gain_available (gst_aravis->camera, NULL))
				arv_camera_set_gain (gst_aravis->camera, gst_aravis->gain, NULL);
			GST_OBJECT_UNLOCK (gst_aravis);
			break;
		case PROP_GAIN_AUTO:
			GST_OBJECT_LOCK (gst_aravis);
			gst_aravis->gain_auto = g_value_get_enum (value);
			gst_aravis->gain_auto_set = TRUE;
			if (gst_aravis->camera != NULL && arv_camera_is_gain_auto_available (gst_aravis->camera, NULL))
				arv_camera_set_gain_auto (gst_aravis->camera, gst_aravis->gain_auto, NULL);
			GST_OBJECT_UNLOCK (gst_aravis);
			break;
		case PROP_EXPOSURE:
			GST_OBJECT_LOCK (gst_aravis);
			gst_aravis->exposure_time_us = g_value_get_double (value);
			if (gst_aravis->camera != NULL &&
			    arv_camera_is_exposure_time_available (gst_aravis->camera, NULL))
				arv_camera_set_exposure_time (gst_aravis->camera, gst_aravis->exposure_time_us, NULL);
			GST_OBJECT_UNLOCK (gst_aravis);
			break;
		case PROP_EXPOSURE_AUTO:
			GST_OBJECT_LOCK (gst_aravis);
			gst_aravis->exposure_auto = g_value_get_enum (value);
			gst_aravis->exposure_auto_set = TRUE;
			if (gst_aravis->camera != NULL &&
			    arv_camera_is_exposure_auto_available (gst_aravis->camera, NULL))
				arv_camera_set_exposure_time_auto (gst_aravis->camera, gst_aravis->exposure_auto, NULL);
			GST_OBJECT_UNLOCK (gst_aravis);
			break;
		case PROP_GAMMA:
			GST_OBJECT_LOCK (gst_aravis);
			gst_aravis->gamma = g_value_get_double (value);
			if (gst_aravis->camera != NULL &&
                            arv_camera_is_feature_available (gst_aravis->camera, "Gamma", NULL)) {
                                double gamma_max, gamma_min;

                                arv_camera_get_float_bounds(gst_aravis->camera, "Gamma", &gamma_min, &gamma_max, NULL);
                                if (gamma_min <= gst_aravis->gamma && gst_aravis->gamma <= gamma_max) {
                                        arv_camera_set_float (gst_aravis->camera, "Gamma",
                                                              gst_aravis->gamma, NULL);
                                }
                        }
                        GST_OBJECT_UNLOCK (gst_aravis);
                        break;
                case PROP_OFFSET_X:
                        gst_aravis->offset_x = g_value_get_int (value);
                        break;
                case PROP_OFFSET_Y:
                        gst_aravis->offset_y = g_value_get_int (value);
                        break;
                case PROP_H_BINNING:
                        gst_aravis->h_binning = g_value_get_int (value);
                        break;
                case PROP_V_BINNING:
                        gst_aravis->v_binning = g_value_get_int (value);
                        break;
                case PROP_PACKET_DELAY:
                        GST_OBJECT_LOCK (gst_aravis);
                        gst_aravis->packet_delay = g_value_get_int64 (value);
                        GST_OBJECT_UNLOCK (gst_aravis);
                        break;
                case PROP_PACKET_SIZE:
                        gst_aravis->packet_size = g_value_get_int (value);
                        break;
                case PROP_AUTO_PACKET_SIZE:
                        gst_aravis->auto_packet_size = g_value_get_boolean (value);
                        break;
                case PROP_PACKET_RESEND:
                        gst_aravis->packet_resend = g_value_get_boolean (value);
                        break;
                case PROP_FEATURES:
                        GST_OBJECT_LOCK (gst_aravis);
                        g_free (gst_aravis->features);
                        gst_aravis->features = g_value_dup_string (value);
                        GST_OBJECT_UNLOCK (gst_aravis);
                        break;
                case PROP_NUM_ARV_BUFFERS:
                        gst_aravis->num_arv_buffers = g_value_get_int (value);
                        break;
                case PROP_USB_MODE:
                        gst_aravis->usb_mode = g_value_get_enum (value);
                        break;
                case PROP_TRIGGER:
                        GST_OBJECT_LOCK (gst_aravis);
                        g_free (gst_aravis->trigger_source);
                        gst_aravis->trigger_source = g_strdup (g_value_get_string (value));
                        GST_OBJECT_UNLOCK (gst_aravis);
                        break;
                case PROP_ADD_REFERENCE_TIMESTAMP_META:
                        GST_OBJECT_LOCK (gst_aravis);
                        gst_aravis->add_reference_timestamp_meta = g_value_get_boolean (value);
                        GST_OBJECT_UNLOCK (gst_aravis);
                        break;
                case PROP_TIMEOUT_POLICY:
                        GST_OBJECT_LOCK (gst_aravis);
                        gst_aravis->timeout_policy = g_value_get_enum (value);
                        GST_OBJECT_UNLOCK (gst_aravis);
                        break;
                case PROP_TIMING_MODE:
                        GST_OBJECT_LOCK (gst_aravis);
                        gst_aravis->timing_mode = g_value_get_enum (value);
                        GST_OBJECT_UNLOCK (gst_aravis);
                        break;
                case PROP_CHUNKS:
                        GST_OBJECT_LOCK (gst_aravis);
                        g_free (gst_aravis->chunks);
                        gst_aravis->chunks = g_value_dup_string (value);
                        GST_OBJECT_UNLOCK (gst_aravis);
                        break;
                case PROP_CHUNKS_CONFIGURE:
                        GST_OBJECT_LOCK (gst_aravis);
                        gst_aravis->chunks_configure = g_value_get_boolean (value);
                        GST_OBJECT_UNLOCK (gst_aravis);
                        break;
                default:
                        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
                        break;
        }
}

static void
gst_aravis_get_property (GObject * object, guint prop_id, GValue * value,
			 GParamSpec * pspec)
{
	GstAravis *gst_aravis = GST_ARAVIS (object);

	GST_DEBUG_OBJECT (gst_aravis, "getting property %s", pspec->name);

	switch (prop_id) {
		case PROP_CAMERA_NAME:
			GST_OBJECT_LOCK (gst_aravis);
			g_value_set_string (value, gst_aravis->camera_name);
			GST_OBJECT_UNLOCK (gst_aravis);
			break;
		case PROP_CAMERA:
			GST_OBJECT_LOCK (gst_aravis);
			g_value_set_object (value, gst_aravis->camera);
			GST_OBJECT_UNLOCK (gst_aravis);
			break;
		case PROP_GAIN:
			GST_OBJECT_LOCK (gst_aravis);
			g_value_set_double (value, gst_aravis->gain);
			GST_OBJECT_UNLOCK (gst_aravis);
			break;
		case PROP_GAIN_AUTO:
			GST_OBJECT_LOCK (gst_aravis);
			if (!gst_aravis->gain_auto_set && gst_aravis->camera != NULL &&
			    arv_camera_is_gain_auto_available (gst_aravis->camera, NULL)) {
				gst_aravis->gain_auto = arv_camera_get_gain_auto(gst_aravis->camera, NULL);
			}
			g_value_set_enum (value, gst_aravis->gain_auto);
			GST_OBJECT_UNLOCK (gst_aravis);
			break;
		case PROP_EXPOSURE:
			GST_OBJECT_LOCK (gst_aravis);
			g_value_set_double (value, gst_aravis->exposure_time_us);
			GST_OBJECT_UNLOCK (gst_aravis);
			break;
		case PROP_EXPOSURE_AUTO:
			GST_OBJECT_LOCK (gst_aravis);
			if (!gst_aravis->exposure_auto_set && gst_aravis->camera != NULL &&
			    arv_camera_is_exposure_auto_available (gst_aravis->camera, NULL)) {
				gst_aravis->exposure_auto = arv_camera_get_exposure_time_auto(gst_aravis->camera, NULL);
			}
			g_value_set_enum (value, gst_aravis->exposure_auto);
			GST_OBJECT_UNLOCK (gst_aravis);
			break;
		case PROP_GAMMA:
			GST_OBJECT_LOCK (gst_aravis);
			g_value_set_double (value, gst_aravis->gamma);
			GST_OBJECT_UNLOCK (gst_aravis);
			break;
		case PROP_OFFSET_X:
			g_value_set_int (value, gst_aravis->offset_x);
			break;
		case PROP_OFFSET_Y:
			g_value_set_int (value, gst_aravis->offset_y);
			break;
		case PROP_H_BINNING:
			GST_OBJECT_LOCK (gst_aravis);
			if (gst_aravis->h_binning < 0 && gst_aravis->camera) {
				arv_camera_get_binning (gst_aravis->camera, &gst_aravis->h_binning, NULL, NULL);
			}
			g_value_set_int (value, gst_aravis->h_binning);
			GST_OBJECT_UNLOCK (gst_aravis);
			break;
		case PROP_V_BINNING:
			GST_OBJECT_LOCK (gst_aravis);
			if (gst_aravis->v_binning < 0 && gst_aravis->camera) {
				arv_camera_get_binning (gst_aravis->camera, NULL, &gst_aravis->v_binning, NULL);
			}
			g_value_set_int (value, gst_aravis->v_binning);
			GST_OBJECT_UNLOCK (gst_aravis);
			break;
		case PROP_PACKET_DELAY:
			GST_OBJECT_LOCK (gst_aravis);
			g_value_set_int64 (value, gst_aravis->packet_delay);
			GST_OBJECT_UNLOCK (gst_aravis);
			break;
        	case PROP_PACKET_SIZE:
                        g_value_set_int (value, gst_aravis->packet_size);
                        break;
        	case PROP_AUTO_PACKET_SIZE:
                        g_value_set_boolean (value, gst_aravis->auto_packet_size);
                        break;
        	case PROP_PACKET_RESEND:
                        g_value_set_boolean (value, gst_aravis->packet_resend);
                        break;
		case PROP_FEATURES:
			g_value_set_string (value, gst_aravis->features);
			break;
		case PROP_NUM_ARV_BUFFERS:
			g_value_set_int (value, gst_aravis->num_arv_buffers);
			break;
		case PROP_USB_MODE:
			g_value_set_enum(value, gst_aravis->usb_mode);
			break;
		case PROP_STREAM:
			GST_OBJECT_LOCK (gst_aravis);
			g_value_set_object (value, gst_aravis->stream);
			GST_OBJECT_UNLOCK (gst_aravis);
                        break;
		case PROP_TRIGGER:
			GST_OBJECT_LOCK (gst_aravis);
			g_value_set_string (value, gst_aravis->trigger_source);
			GST_OBJECT_UNLOCK (gst_aravis);
			break;
		case PROP_ADD_REFERENCE_TIMESTAMP_META:
			GST_OBJECT_LOCK (gst_aravis);
			g_value_set_boolean (value, gst_aravis->add_reference_timestamp_meta);
			GST_OBJECT_UNLOCK (gst_aravis);
			break;
		case PROP_TIMEOUT_POLICY:
			GST_OBJECT_LOCK (gst_aravis);
			g_value_set_enum (value, gst_aravis->timeout_policy);
			GST_OBJECT_UNLOCK (gst_aravis);
			break;
		case PROP_TIMING_MODE:
			GST_OBJECT_LOCK (gst_aravis);
			g_value_set_enum (value, gst_aravis->timing_mode);
			GST_OBJECT_UNLOCK (gst_aravis);
			break;
		case PROP_CHUNKS:
			GST_OBJECT_LOCK (gst_aravis);
			g_value_set_string (value, gst_aravis->chunks);
			GST_OBJECT_UNLOCK (gst_aravis);
			break;
		case PROP_CHUNKS_CONFIGURE:
			GST_OBJECT_LOCK (gst_aravis);
			g_value_set_boolean (value, gst_aravis->chunks_configure);
			GST_OBJECT_UNLOCK (gst_aravis);
			break;
		default:
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
			break;
	}
}

static gboolean
gst_aravis_query (GstBaseSrc *bsrc, GstQuery *query)
{
	GstAravis *src = GST_ARAVIS (bsrc);
	gboolean res = FALSE;

	switch (GST_QUERY_TYPE (query))
	{
		case GST_QUERY_LATENCY:
		{
			GstClockTime min_latency;
			GstClockTime max_latency;

			/* device must be open */
			if (!src->stream)
			{
				GST_WARNING_OBJECT (src, "Can't give latency since device isn't open !");
				goto done;
			}

			/* we must have a framerate */
                        if (!gst_aravis_uses_fixed_timing (src) || src->frame_rate <= 0.0)
			{
				GST_WARNING_OBJECT (src, "Can't give latency since framerate isn't fixated !");
				goto done;
			}

			/* min latency is the time to capture one frame/field */
                        min_latency = gst_util_gdouble_to_guint64 ((gdouble) GST_SECOND / src->frame_rate);

			/* max latency is set to NONE because cameras may enter trigger mode
			   and not deliver images for an unspecified amount of time */
			max_latency = GST_CLOCK_TIME_NONE;

			GST_DEBUG_OBJECT (bsrc, "report latency min %" GST_TIME_FORMAT " max %" GST_TIME_FORMAT,
					  GST_TIME_ARGS (min_latency), GST_TIME_ARGS (max_latency));

			/* we are always live, the min latency is 1 frame and the max latency is
			 * the complete buffer of frames. */
			gst_query_set_latency (query, TRUE, min_latency, max_latency);

			res = TRUE;
			break;
		}
		default:
		{
			res = GST_BASE_SRC_CLASS (gst_aravis_parent_class)->query (bsrc, query);
			break;
		}
	}

done:

	return res;
}

static void
gst_aravis_class_init (GstAravisClass * klass)
{
	GObjectClass *gobject_class = G_OBJECT_CLASS (klass);
	GstElementClass *element_class = GST_ELEMENT_CLASS (klass);
	GstBaseSrcClass *gstbasesrc_class = GST_BASE_SRC_CLASS (klass);
	GstPushSrcClass *gstpushsrc_class = GST_PUSH_SRC_CLASS (klass);

	gobject_class->finalize = GST_DEBUG_FUNCPTR (gst_aravis_finalize);
	gobject_class->set_property = GST_DEBUG_FUNCPTR (gst_aravis_set_property);
	gobject_class->get_property = GST_DEBUG_FUNCPTR (gst_aravis_get_property);

	properties[PROP_CAMERA_NAME] =
		g_param_spec_string ("camera-name",
				     "Camera name",
				     "Name of the camera",
				     NULL,
				     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	properties[PROP_CAMERA] =
		g_param_spec_object ("camera",
				     "Camera Object",
				     "Camera instance to retrieve additional information",
				     ARV_TYPE_CAMERA,
				     G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
	properties[PROP_GAIN] =
		g_param_spec_double ("gain",
				     "Gain",
				     "Gain (dB)",
				     -1.0, 500.0, 0.0,
				     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	properties[PROP_GAIN_AUTO] =
		g_param_spec_enum ("gain-auto",
				   "Auto Gain",
				   "Auto Gain Mode",
				   GST_TYPE_ARV_AUTO, ARV_AUTO_OFF,
				   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	properties[PROP_EXPOSURE] =
		g_param_spec_double ("exposure",
				     "Exposure",
				     "Exposure time (µs)",
				     -1, 100000000.0, 500.0,
				     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	properties[PROP_EXPOSURE_AUTO] =
		g_param_spec_enum ("exposure-auto",
				   "Auto Exposure",
				   "Auto Exposure Mode",
				   GST_TYPE_ARV_AUTO, ARV_AUTO_OFF,
				   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	properties[PROP_GAMMA] =
		g_param_spec_double ("gamma",
				     "Gamma",
				     "Gamma",
				     0.0, 3.9, 1.0,
				     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	properties[PROP_OFFSET_X] =
		g_param_spec_int ("offset-x",
				  "x Offset",
				  "Offset in x direction",
				  0, G_MAXINT, 0,
				  G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	properties[PROP_OFFSET_Y] =
		g_param_spec_int ("offset-y",
				  "y Offset",
				  "Offset in y direction",
				  0, G_MAXINT, 0,
				  G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	properties[PROP_H_BINNING] =
		g_param_spec_int ("h-binning",
				  "Horizontal binning",
				  "CCD horizontal binning",
				  1, G_MAXINT, 1,
				  G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	properties[PROP_V_BINNING] =
		g_param_spec_int ("v-binning",
				  "Vertical binning",
				  "CCD vertical binning",
				  1, G_MAXINT, 1,
				  G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	properties[PROP_PACKET_DELAY] =
		g_param_spec_int64 ("packet-delay",
				    "Packet delay",
				    "GigEVision streaming inter packet delay (in ns, -1 = default)",
				    0, G_MAXINT64 / 1000000000LL, 0,
				    G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	properties[PROP_PACKET_SIZE] =
		g_param_spec_int ("packet-size",
				  "Packet size",
				  "GigEVision streaming packet size",
				  ARV_GVSP_PACKET_PROTOCOL_OVERHEAD (FALSE), 65500, 1500,
				  G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	properties[PROP_AUTO_PACKET_SIZE] =
		g_param_spec_boolean ("auto-packet-size",
				      "Auto Packet Size",
				      "Negotiate GigEVision streaming packet size",
				      FALSE,
				      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	properties[PROP_PACKET_RESEND] =
		g_param_spec_boolean ("packet-resend",
				      "Packet Resend",
				      "Request dropped packets to be reissued by the camera",
				      TRUE,
				      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	properties[PROP_FEATURES] =
		g_param_spec_string ("features",
				     "String of feature values",
				     "Additional configuration parameters as a space separated list of feature assignations",
				     NULL,
				     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	properties[PROP_NUM_ARV_BUFFERS] =
		g_param_spec_int ("num-arv-buffers",
				  "Number of Buffers allocated",
				  "Number of video buffers to allocate for video frames",
				  1, G_MAXINT, GST_ARAVIS_DEFAULT_N_BUFFERS,
				  G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	properties[PROP_USB_MODE] =
		g_param_spec_enum ("usb-mode",
				   "USB mode",
				   "USB mode (synchronous/asynchronous)",
				   GST_TYPE_ARV_USB_MODE, ARV_UV_USB_MODE_DEFAULT,
				   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	properties[PROP_STREAM] =
		g_param_spec_object ("stream",
				     "Stream Object",
				     "Stream instance to retrieve additional information",
				     ARV_TYPE_STREAM,
				     G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
	properties[PROP_TRIGGER] =
                g_param_spec_string("trigger",
                                    "Configure the trigger mode",
                                    "Enable the trigger mode using the given source",
                                    NULL,
                                    G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	properties[PROP_ADD_REFERENCE_TIMESTAMP_META] =
                g_param_spec_boolean("add-reference-timestamp-meta",
                                     "Add reference timestamp meta",
                                     "Add a GstReferenceTimestampMeta with timestamp/x-ptp reference"
                                     " caps to buffers, carrying the device timestamp. Only an"
                                     " absolute time if the device clock is PTP-synchronized",
                                     FALSE,
                                     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	properties[PROP_TIMEOUT_POLICY] =
		g_param_spec_enum ("timeout-policy",
				   "Timeout policy",
				   "How empty buffer waits are handled: error or wait",
				   GST_TYPE_ARV_TIMEOUT_POLICY,
				   GST_ARAVIS_TIMEOUT_POLICY_ERROR,
				   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	properties[PROP_TIMING_MODE] =
		g_param_spec_enum ("timing-mode",
				   "Timing mode",
				   "Whether the source timing is fixed-rate or sparse/irregular",
				   GST_TYPE_ARV_TIMING_MODE,
				   GST_ARAVIS_TIMING_MODE_FIXED,
				   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	properties[PROP_CHUNKS] =
		g_param_spec_string ("chunks",
				     "Chunks",
				     "Chunks to enable on the camera and attach to each buffer, as a comma separated list"
				     " of ChunkSelector entries, e.g. \"ExposureTime,Gain,FrameID\". The values are"
				     " attached as a GstCustomMeta named \"" GST_ARAVIS_CHUNK_META_NAME "\": a"
				     " GstStructure with one field per chunk (float: gdouble, integer: gint64, boolean,"
				     " enumeration and string: string). Empty (default): chunk mode is left as"
				     " configured and nothing is attached. Needs GStreamer >= 1.20",
				     NULL,
				     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	properties[PROP_CHUNKS_CONFIGURE] =
		g_param_spec_boolean ("chunks-configure",
				      "Configure chunks",
				      "Enable the listed chunks on the camera (chunk mode on, these chunks on, all"
				      " others off), before \"features\" is applied, so \"features\" can"
				      " complete or override it. false: leave the chunk configuration to"
				      " \"features\" or the camera and only read the listed chunks",
				      TRUE,
				      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties (gobject_class,
					   G_N_ELEMENTS (properties),
					   properties);

        gst_aravis_signals[SIGNAL_SOFTWARE_TRIGGER] =
                g_signal_new ("software-trigger", G_TYPE_FROM_CLASS (klass),
                              G_SIGNAL_RUN_LAST | G_SIGNAL_ACTION,
                              G_STRUCT_OFFSET (GstAravisClass,
                                               software_trigger), NULL, NULL, NULL,
                              G_TYPE_NONE, 0);
        gst_aravis_signals[SIGNAL_SET_FEATURES] =
                g_signal_new ("set-features", G_TYPE_FROM_CLASS (klass),
                              G_SIGNAL_RUN_LAST | G_SIGNAL_ACTION,
                              G_STRUCT_OFFSET (GstAravisClass,
                                               set_features), NULL, NULL, NULL,
                              G_TYPE_BOOLEAN, 1, G_TYPE_STRING);
        gst_aravis_signals[SIGNAL_SET_BOOLEAN_FEATURE] =
                g_signal_new ("set-boolean-feature", G_TYPE_FROM_CLASS (klass),
                              G_SIGNAL_RUN_LAST | G_SIGNAL_ACTION,
                              G_STRUCT_OFFSET (GstAravisClass,
                                               set_boolean_feature), NULL, NULL, NULL,
                              G_TYPE_BOOLEAN, 2, G_TYPE_STRING,G_TYPE_BOOLEAN);
        gst_aravis_signals[SIGNAL_SET_INTEGER_FEATURE] =
                g_signal_new ("set-integer-feature", G_TYPE_FROM_CLASS (klass),
                              G_SIGNAL_RUN_LAST | G_SIGNAL_ACTION,
                              G_STRUCT_OFFSET (GstAravisClass,
                                               set_integer_feature), NULL, NULL, NULL,
                              G_TYPE_BOOLEAN, 2, G_TYPE_STRING, G_TYPE_INT64);
        gst_aravis_signals[SIGNAL_SET_FLOAT_FEATURE] =
                g_signal_new ("set-float-feature", G_TYPE_FROM_CLASS (klass),
                              G_SIGNAL_RUN_LAST | G_SIGNAL_ACTION,
                              G_STRUCT_OFFSET (GstAravisClass,
                                               set_float_feature), NULL, NULL, NULL,
                              G_TYPE_BOOLEAN, 2, G_TYPE_STRING, G_TYPE_DOUBLE);

        GST_DEBUG_CATEGORY_INIT (aravis_debug, "aravissrc", 0, "Aravis interface");

	gst_element_class_set_details_simple (element_class,
					      "Aravis Video Source",
					      "Source/Video",
					      "Aravis based source",
					      "Emmanuel Pacaud <emmanuel.pacaud@free.fr>");
	gst_element_class_add_pad_template (element_class,
					    gst_static_pad_template_get (&aravis_src_template));

	gstbasesrc_class->get_caps = GST_DEBUG_FUNCPTR (gst_aravis_get_caps);
	gstbasesrc_class->set_caps = GST_DEBUG_FUNCPTR (gst_aravis_set_caps);
	gstbasesrc_class->fixate = GST_DEBUG_FUNCPTR (gst_aravis_fixate_caps);
	gstbasesrc_class->start = GST_DEBUG_FUNCPTR (gst_aravis_start);
	gstbasesrc_class->stop = GST_DEBUG_FUNCPTR (gst_aravis_stop);
	gstbasesrc_class->unlock = GST_DEBUG_FUNCPTR (gst_aravis_unlock);
	gstbasesrc_class->unlock_stop = GST_DEBUG_FUNCPTR (gst_aravis_unlock_stop);
        gstbasesrc_class->query = GST_DEBUG_FUNCPTR (gst_aravis_query);

	/* No get_times: a capture source must not wait on the clock for its own
	 * timestamps (GstBaseSrc would sync live buffers to their PTS, anchored at
	 * the first buffer pushed, so a late first buffer held every frame back
	 * for good while it waited in the stream's output queue). The camera
	 * paces the frames; like v4l2src, the PTS is the capture moment in
	 * running time, always in the past. */

	gstpushsrc_class->create = GST_DEBUG_FUNCPTR (gst_aravis_create);

        klass->software_trigger = gst_aravis_software_trigger;
        klass->set_features = gst_aravis_set_features;
        klass->set_boolean_feature = gst_aravis_set_boolean_feature;
        klass->set_integer_feature = gst_aravis_set_integer_feature;
        klass->set_float_feature = gst_aravis_set_float_feature;
}

static gboolean
plugin_init (GstPlugin * plugin)
{
#if GST_CHECK_VERSION(1, 20, 0)
	/* No tags: elements copy it along with the buffer's other metadata. */
	if (gst_meta_get_info (GST_ARAVIS_CHUNK_META_NAME) == NULL) {
                const gchar *tags[] = { NULL };
		gst_meta_register_custom (GST_ARAVIS_CHUNK_META_NAME, tags, NULL, NULL, NULL);
        }
#endif
        return gst_element_register (plugin, "aravissrc", GST_RANK_NONE, GST_TYPE_ARAVIS);
}

#define PACKAGE "aravis"

GST_PLUGIN_DEFINE (GST_VERSION_MAJOR,
		   GST_VERSION_MINOR,
		   aravis,
		   "Aravis Video Source",
		   plugin_init,
		   ARAVIS_VERSION,
		   "LGPL",
		   "aravis",
		   "http://blogs.gnome.org/emmanuel")
