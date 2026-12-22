/* Aravis - Digital camera library
 *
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

#include <arvmiscprivate.h>
#include <arvdebugprivate.h>
#include <arvversion.h>
#include <string.h>
#include <math.h>
#include <stdio.h>
#include <zlib.h>

#ifdef G_OS_WIN32
	 #include <windows.h>
#endif

/**
 * arv_get_major_version:
 *
 * Returns the major version number of the Aravis library.
 *
 * For example, in Aravis version 0.8.20 this is 0.
 *
 * This function is in the library, so it represents the Aravis library
 * your code is running against. Contrast with the %ARAVIS_MAJOR_VERSION
 * macro, which represents the major version of the Aravis headers you
 * have included when compiling your code.
 *
 * Returns: the major version number of the Aravis library
 *
 * Since: 0.8.20
 */

guint
arv_get_major_version (void)
{
        return ARAVIS_MAJOR_VERSION;
}

/**
 * arv_get_minor_version:
 *
 * Returns the minor version number of the Aravis library.
 *
 * For example, in Aravis version 0.8.20 this is 8.
 *
 * This function is in the library, so it represents the Aravis library
 * your code is running against. Contrast with the %ARAVIS_MINOR_VERSION
 * macro, which represents the minor version of the Aravis headers you
 * have included when compiling your code.
 *
 * Returns: the minor version number of the Aravis library
 *
 * Since: 0.8.20
 */

guint
arv_get_minor_version (void)
{
        return ARAVIS_MINOR_VERSION;
}

/**
 * arv_get_micro_version:
 *
 * Returns the micro version number of the Aravis library.
 *
 * For example, in Aravis version 0.8.20 this is 20.
 *
 * This function is in the library, so it represents the Aravis library
 * your code is running against. Contrast with the %ARAVIS_MICRO_VERSION
 * macro, which represents the micro version of the Aravis headers you
 * have included when compiling your code.
 *
 * Returns: the micro version number of the Aravis library
 *
 * Since: 0.8.20
 */

guint
arv_get_micro_version (void)
{
        return ARAVIS_MICRO_VERSION;
}

typedef struct _ArvHistogramVariable ArvHistogramVariable;

struct _ArvHistogramVariable {
	char *name;

	guint64 counter;

	guint64	and_more;
	guint64	and_less;
        guint64	last_seen_maximum;

	double maximum;
        double minimum;

	guint64 *bins;
};

struct _ArvHistogram {
	guint n_variables;
	guint n_bins;
	double bin_step;
        double offset;

	ArvHistogramVariable *variables;

        gint  ref_count;
};

/**
 * arv_histogram_new: (skip)
 * @n_variables: number of variables
 * @n_bins: number of bins for each histogram
 * @bin_step: bin step
 * @offset: offset of the first bin
 * Return value: a new #ArvHistogram structure
 */

ArvHistogram *
arv_histogram_new (unsigned int n_variables, unsigned n_bins, double bin_step, double offset)
{
	ArvHistogram *histogram;
	unsigned int i;

	g_return_val_if_fail (n_variables > 0, NULL);
	g_return_val_if_fail (n_bins > 0, NULL);
	g_return_val_if_fail (bin_step > 0, NULL);

	histogram = g_new0 (ArvHistogram, 1);

        histogram->ref_count = 1;

	histogram->n_variables = n_variables;
	histogram->n_bins = n_bins;
	histogram->bin_step = bin_step;
	histogram->offset = offset;

	histogram->variables = g_new0 (ArvHistogramVariable, n_variables);

	for (i = 0; i < histogram->n_variables; i++) {
		histogram->variables[i].name = g_strdup_printf ("var%d", i);
		histogram->variables[i].bins = g_new (guint64, histogram->n_bins);
	}

	arv_histogram_reset (histogram);

	return histogram;
}

ArvHistogram *
arv_histogram_ref (ArvHistogram *histogram)
{
        g_return_val_if_fail (histogram != NULL, NULL);

        g_atomic_int_inc (&histogram->ref_count);

        return histogram;
}

void
arv_histogram_unref (ArvHistogram *histogram)
{
	g_return_if_fail (histogram != NULL);

        if (g_atomic_int_dec_and_test (&histogram->ref_count)) {
                guint j;

                if (histogram->variables != NULL) {
                        for (j = 0; j < histogram->n_variables && histogram->variables[j].bins != NULL; j++) {
                                g_free (histogram->variables[j].name);
                                g_free (histogram->variables[j].bins);
                        }
                        g_free (histogram->variables);
                }
                g_free (histogram);
        }
}

GType
arv_histogram_get_type (void)
{
	GType type_id = 0;

	if (type_id == 0)
		type_id = g_pointer_type_register_static ("ArvHistogram");

	return type_id;
}

void
arv_histogram_reset (ArvHistogram *histogram)
{
	ArvHistogramVariable *variable;
	int i, j;

	g_return_if_fail (histogram != NULL);

	for (j = 0; j < histogram->n_variables; j++) {
		variable = &histogram->variables[j];

		variable->minimum = G_MAXDOUBLE;
		variable->maximum = -G_MAXDOUBLE;
		variable->last_seen_maximum = 0;
		variable->and_more = variable->and_less = 0;
                variable->counter = 0;
		for (i = 0; i < histogram->n_bins; i++)
			variable->bins[i] = 0;
	}
}

void
arv_histogram_set_variable_name (ArvHistogram *histogram, unsigned int id, char const *name)
{
	g_return_if_fail (histogram != NULL);
	g_return_if_fail (id < histogram->n_variables);

        g_free (histogram->variables[id].name);
        histogram->variables[id].name = g_strdup (name);
}

gboolean
arv_histogram_fill (ArvHistogram *histogram, guint id, int value)
{
	ArvHistogramVariable *variable;
	unsigned int class;

        g_return_val_if_fail (histogram != NULL, FALSE);
        g_return_val_if_fail (id < histogram->n_variables, FALSE);

	variable = &histogram->variables[id];

	if (variable->minimum > value)
		variable->minimum = value;

	if (variable->maximum < value) {
		variable->maximum = value;
		variable->last_seen_maximum = variable->counter;
	}

	class = (value - histogram->offset) / histogram->bin_step;

	if (value < histogram->offset)
		variable->and_less++;
	else if (class >= histogram->n_bins)
		variable->and_more++;
	else
		variable->bins[class]++;

	variable->counter++;

	return TRUE;
}

char *
arv_histogram_to_string (const ArvHistogram *histogram)
{
	int i, j, bin_max;
	gboolean max_found = FALSE;
	GString *string;

	g_return_val_if_fail (histogram != NULL, NULL);

	string = g_string_new ("");

	bin_max = 0;
	for (i = histogram->n_bins - 1; i > 0 && !max_found; i--) {
		for (j = 0; j < histogram->n_variables && !max_found; j++) {
			if (histogram->variables[j].bins[i] != 0) {
				bin_max = i;
				max_found = TRUE;
			}
		}
	}

	if (bin_max >= histogram->n_bins)
		bin_max = histogram->n_bins - 1;

	for (j = 0; j < histogram->n_variables; j++) {
		if (j == 0)
			g_string_append (string, "    bins    ");
		g_string_append_printf (string, ";%12.12s",
					histogram->variables[j].name != NULL ?
					histogram->variables[j].name :
					"  ----  ");
	}
	g_string_append (string, "\n");

	for (i = 0; i <= bin_max; i++) {
		for (j = 0; j < histogram->n_variables; j++) {
			if (j == 0)
				g_string_append_printf (string, "%12g", (double) i * histogram->bin_step + histogram->offset);
			g_string_append_printf (string, ";%12llu", (unsigned long long) histogram->variables[j].bins[i]);
		}
		g_string_append (string, "\n");
	}

	g_string_append (string, "-------------\n");

	for (j = 0; j < histogram->n_variables; j++) {
		if (j == 0)
			g_string_append_printf (string, ">=%10g", (double) i * histogram->bin_step + histogram->offset);
		g_string_append_printf (string, ";%12llu", (unsigned long long) histogram->variables[j].and_more);
	}
	g_string_append (string, "\n");

	for (j = 0; j < histogram->n_variables; j++) {
		if (j == 0)
			g_string_append_printf (string, "< %10g", histogram->offset);
		g_string_append_printf (string, ";%12" G_GUINT64_FORMAT , histogram->variables[j].and_less);
	}
	g_string_append (string, "\n");

	for (j = 0; j < histogram->n_variables; j++) {
		if (j == 0)
			g_string_append (string, "min         ");
		if (histogram->variables[j].minimum != G_MAXDOUBLE)
			g_string_append_printf (string, "%c%12g", j == 0 ? ':' : ';',
                                                histogram->variables[j].minimum);
		else
			g_string_append_printf (string, "%c%12s", j == 0 ? ':' : ';', "n/a");
	}
	g_string_append (string, "\n");

	for (j = 0; j < histogram->n_variables; j++) {
		if (j == 0)
			g_string_append (string, "max         ");
		if (histogram->variables[j].maximum != -G_MAXDOUBLE)
			g_string_append_printf (string, "%c%12g", j == 0 ? ':' : ';',
                                                histogram->variables[j].maximum);
		else
			g_string_append_printf (string, "%c%12s", j == 0 ? ':' : ';', "n/a");
	}
	g_string_append (string, "\n");

	for (j = 0; j < histogram->n_variables; j++) {
		if (j == 0)
			g_string_append (string, "last max at ");
		g_string_append_printf (string, "%c%12" G_GUINT64_FORMAT, j == 0 ? ':' : ';',
                                        histogram->variables[j].last_seen_maximum);
	}
	g_string_append (string, "\n");

	for (j = 0; j < histogram->n_variables; j++) {
		if (j == 0)
			g_string_append (string, "counter     ");
		g_string_append_printf (string, ":%12llu", (unsigned long long) histogram->variables[j].counter);
	}

        return arv_g_string_free_and_steal(string);
}

ArvValue *
arv_value_new_double (double v_double)
{
	ArvValue *value = g_new (ArvValue, 1);
	value->type = G_TYPE_DOUBLE;
	value->data.v_double = v_double;

	return value;
}

ArvValue *
arv_value_new_int64 (gint64 v_int64)
{
	ArvValue *value = g_new (ArvValue, 1);
	value->type = G_TYPE_INT64;
	value->data.v_int64 = v_int64;

	return value;
}

void
arv_value_free (ArvValue *value)
{
	g_free (value);
}

void
arv_value_copy (ArvValue *to, const ArvValue *from)
{
	*to = *from;
}

static ArvValue *
arv_value_duplicate (const ArvValue *from)
{
	ArvValue *value;

	if (from == NULL)
		return NULL;

	value = g_new (ArvValue, 1);
	*value = *from;

	return value;
}

GType
arv_value_get_type (void)
{
	GType type_id = 0;

	if (type_id == 0)
		type_id = g_boxed_type_register_static ("ArvValue",
							(GBoxedCopyFunc) arv_value_duplicate,
							(GBoxedFreeFunc) arv_value_free);

	return type_id;
}

void
arv_value_set_int64 (ArvValue *value, gint64 v_int64)
{
	value->type = G_TYPE_INT64;
	value->data.v_int64 = v_int64;
}

void
arv_value_set_double (ArvValue *value, double v_double)
{
	value->type = G_TYPE_DOUBLE;
	value->data.v_double = v_double;
}

gint64
arv_value_get_int64 (ArvValue *value)
{
	if (value->type == G_TYPE_INT64)
		return value->data.v_int64;
	else
		return (gint64) value->data.v_double;
}

double
arv_value_get_double (ArvValue *value)
{
	if (value->type == G_TYPE_INT64)
		return (double) value->data.v_int64;
	else
		return value->data.v_double;
}

gboolean
arv_value_holds_int64 (ArvValue *value)
{
	return value->type == G_TYPE_INT64;
}

double
arv_value_holds_double (ArvValue *value)
{
	return value->type == G_TYPE_DOUBLE;
}

void
arv_copy_memory_with_endianness (void *to, size_t to_size, guint to_endianness,
				void *from, size_t from_size, guint from_endianness)
{
	char *to_ptr;
	char *from_ptr;
	int i;

	g_return_if_fail (to != NULL);
	g_return_if_fail (from != NULL);

	if (to_endianness == G_LITTLE_ENDIAN &&
	    from_endianness == G_BIG_ENDIAN) {
		to_ptr = to;
		from_ptr = ((char *) from) + from_size - 1;
		if (to_size <= from_size) {
			for (i = 0; i < to_size; i++, to_ptr++, from_ptr--)
				*to_ptr = *from_ptr;
		} else {
			for (i = 0; i < from_size; i++, to_ptr++, from_ptr--)
				*to_ptr = *from_ptr;
			memset (((char *) to) + from_size, 0, to_size - from_size);
		}
	} else if (to_endianness == G_BIG_ENDIAN &&
		   from_endianness == G_LITTLE_ENDIAN) {
		to_ptr = ((char *) to) + to_size - 1;
		from_ptr = from;
		if (to_size <= from_size) {
			for (i = 0; i < to_size; i++, to_ptr--, from_ptr++)
				*to_ptr = *from_ptr;
		} else {
			for (i = 0; i < from_size; i++, to_ptr--, from_ptr++)
				*to_ptr = *from_ptr;
			memset (to, 0, to_size - from_size);
		}
	} else if (to_endianness == G_LITTLE_ENDIAN &&
		   from_endianness == G_LITTLE_ENDIAN) {
		if (to_size <= from_size)
			memcpy (to, from, to_size);
		else {
			memcpy (to, from, from_size);
			memset (((char *) to) + from_size, 0, to_size - from_size);
		}
	} else if (to_endianness == G_BIG_ENDIAN &&
		   from_endianness == G_BIG_ENDIAN) {
		if (to_size <= from_size)
			memcpy (to, ((char *) from) + from_size - to_size, to_size);
		else {
			memcpy (((char *) to) + to_size - from_size, from, from_size);
			memset (to, 0, to_size - from_size);
		}
	} else
		g_assert_not_reached ();
}

#define ARV_DECOMPRESS_CHUNK 16384

/**
 * arv_decompress:
 * @input_buffer: compressed data
 * @input_buffer: size of compressed data
 * @output_size: (out): placeholder for inflated data
 * Return value: (transfer full): a newly allocated buffer
 **/

void *
arv_decompress (void *input_buffer, size_t input_size, size_t *output_size)
{
	z_stream stream;
	GByteArray *output;
	guchar z_stream_output[ARV_DECOMPRESS_CHUNK];
	unsigned have;
	int result;

	g_return_val_if_fail (input_buffer != NULL, NULL);
	g_return_val_if_fail (input_size > 0, NULL);

	/* allocate inflate state */
	stream.zalloc = Z_NULL;
	stream.zfree = Z_NULL;
	stream.opaque = Z_NULL;
	stream.avail_in = 0;
	stream.next_in = Z_NULL;
	stream.data_type = Z_UNKNOWN;

	g_return_val_if_fail (inflateInit2(&stream, -MAX_WBITS) == Z_OK, NULL);

	output = g_byte_array_new ();

	/* decompress until deflate stream ends or end of file */
	do {
		stream.avail_in = MIN (input_size, ARV_DECOMPRESS_CHUNK);
		stream.next_in = input_buffer;

		arv_info_misc ("[Decompress] Input ptr = 0x%p - Chunk size = %d - %c",
				(void *) stream.next_in, stream.avail_in, *stream.next_in);

		input_size -= stream.avail_in;
		input_buffer = ((char *) input_buffer) + stream.avail_in;

		/* run inflate() on input until output buffer not full */
		do {
			stream.avail_out = ARV_DECOMPRESS_CHUNK;
			stream.next_out = z_stream_output;
			result = inflate(&stream, Z_NO_FLUSH);
			if (result == Z_STREAM_ERROR) {
				arv_warning_misc ("[Decompress] Z_STREAM_ERROR");
				goto CLEANUP;
			}

			switch (result) {
				case Z_NEED_DICT:
					arv_warning_misc ("[Decompress] Z_NEED_DICT");
					goto CLEANUP;
				case Z_DATA_ERROR:
					arv_warning_misc ("[Decompress] Z_DATA_ERROR");
					goto CLEANUP;
				case Z_MEM_ERROR:
					arv_warning_misc ("[Decompress] Z_MEM_ERROR");
					goto CLEANUP;
			}

			have = ARV_DECOMPRESS_CHUNK - stream.avail_out;
			g_byte_array_append (output, z_stream_output, have);
		} while (stream.avail_out == 0);

		/* done when inflate() says it's done */
	} while (input_size > 0 && result != Z_STREAM_END);

	/* clean up and return */
	inflateEnd(&stream);

	if (result != Z_STREAM_END) {
		arv_warning_misc ("[Decompress] !Z_STREAM_END");
		g_byte_array_free (output, TRUE);
		if (output_size != NULL)
			*output_size = 0;
		return NULL;
	}

	if (output_size != NULL)
		*output_size = output->len;

	return g_byte_array_free (output, FALSE);

CLEANUP:

	if (output_size != NULL)
		*output_size = 0;

	g_byte_array_free (output, TRUE);
	inflateEnd(&stream);

	return NULL;
}

/**
 * SECTION: arvgst
 * @short_description: Gstreamer utilities
 */

#define ARV_MAKE_FOURCC(a,b,c,d)        ((guint32)((a)|(b)<<8|(c)<<16|(d)<<24))

typedef struct {
	ArvPixelFormat pixel_format;
	const char *gst_caps_string;
	const char *name;
	const char *format;
	const char *gst_0_10_caps_string;
	const char *name_0_10;
	int bpp;
	int depth;
	guint32 fourcc;
} ArvGstCapsInfos;

ArvGstCapsInfos arv_gst_caps_infos[] = {
	{
		ARV_PIXEL_FORMAT_MONO_8,
		"video/x-raw, format=(string)GRAY8",
		"video/x-raw", 		"GRAY8",
		"video/x-raw-gray, bpp=(int)8, depth=(int)8",
		"video/x-raw-gray",	8,	8,	0
	},
	{
		ARV_PIXEL_FORMAT_MONO_16,
		"video/x-raw, format=(string)GRAY16_LE",
		"video/x-raw",		"GRAY16_LE",
		"video/x-raw-gray, bpp=(int)16, depth=(int)16",
		"video/x-raw-gray",	16,	16,	0
	},
	{
		ARV_PIXEL_FORMAT_MONO_12,
		"video/x-raw, format=(string)GRAY16_LE",
		"video/x-raw",		"GRAY16_LE",
		"video/x-raw-gray, bpp=(int)16, depth=(int)12",
		"video/x-raw-gray",	16,	12,	0
	},
	{
		ARV_PIXEL_FORMAT_MONO_12P,
		"video/x-raw, format=(string)GRAY16_LE",
		"video/x-raw",		"GRAY16_LE",
		"video/x-raw-gray, bpp=(int)16, depth=(int)12",
		"video/x-raw-gray",	12,	12,	0
	},
	{
		ARV_PIXEL_FORMAT_MONO_12_PACKED,
		"video/x-raw, format=(string)GRAY16_LE",
		"video/x-raw",		"GRAY16_LE",
		"video/x-raw-gray, bpp=(int)12, depth=(int)12",
		"video/x-raw-gray",	12,	12,	0
	},
	{
		ARV_PIXEL_FORMAT_MONO_14,
		"video/x-raw, format=(string)GRAY16_LE",
		"video/x-raw",		"GRAY16_LE",
		"video/x-raw-gray, bpp=(int)16, depth=(int)14",
		"video/x-raw-gray",	16,	14,	0
	},
	{
		ARV_PIXEL_FORMAT_MONO_10,
		"video/x-raw, format=(string)GRAY16_LE",
		"video/x-raw", 		"GRAY16_LE",
		"video/x-raw-gray, bpp=(int)16, depth=(int)10",
		"video/x-raw-gray",	16,	10,	0
	},
	{
		ARV_PIXEL_FORMAT_MONO_10P,
		"video/x-raw, format=(string)GRAY16_LE",
		"video/x-raw",		"GRAY16_LE",
		"video/x-raw-gray, bpp=(int)10, depth=(int)10",
		"video/x-raw-gray",	10,	10,	0
	},
	{
		ARV_PIXEL_FORMAT_MONO_10_PACKED,
		"video/x-raw, format=(string)GRAY16_LE",
		"video/x-raw",		"GRAY16_LE",
		"video/x-raw-gray, bpp=(int)10, depth=(int)10",
		"video/x-raw-gray",	10,	10,	0
	},
	{
		ARV_PIXEL_FORMAT_BAYER_GR_8,
		"video/x-bayer, format=(string)grbg",
		"video/x-bayer",	"grbg",
		"video/x-raw-bayer, format=(string)grbg, bpp=(int)8, depth=(int)8",
		"video/x-raw-bayer",	8,	8,	ARV_MAKE_FOURCC ('g','r','b','g')
	},
	{
		ARV_PIXEL_FORMAT_BAYER_RG_8,
		"video/x-bayer, format=(string)rggb",
		"video/x-bayer",	"rggb",
		"video/x-raw-bayer, format=(string)rggb, bpp=(int)8, depth=(int)8",
		"video/x-raw-bayer",	8,	8,	ARV_MAKE_FOURCC ('r','g','g','b')
	},
	{
		ARV_PIXEL_FORMAT_BAYER_GB_8,
		"video/x-bayer, format=(string)gbrg",
		"video/x-bayer",	"gbrg",
		"video/x-raw-bayer, format=(string)gbrg, bpp=(int)8, depth=(int)8",
		"video/x-raw-bayer",	8,	8,	ARV_MAKE_FOURCC ('g','b','r','g')
	},
	{
		ARV_PIXEL_FORMAT_BAYER_BG_8,
		"video/x-bayer, format=(string)bggr",
		"video/x-bayer",	"bggr",
		"video/x-raw-bayer, format=(string)bggr, bpp=(int)8, depth=(int)8",
		"video/x-raw-bayer",	8,	8,	ARV_MAKE_FOURCC ('b','g','g','r')
	},
	{
		ARV_PIXEL_FORMAT_BAYER_GR_10,
		"video/x-bayer, format=(string)grbg10le",
		"video/x-bayer",	"grbg10le",
	},
	{
		ARV_PIXEL_FORMAT_BAYER_RG_10,
		"video/x-bayer, format=(string)rggb10le",
		"video/x-bayer",	"rggb10le",
	},
	{
		ARV_PIXEL_FORMAT_BAYER_GB_10,
		"video/x-bayer, format=(string)gbrg10le",
		"video/x-bayer",	"gbrg10le",
	},
	{
		ARV_PIXEL_FORMAT_BAYER_BG_10,
		"video/x-bayer, format=(string)bggr10le",
		"video/x-bayer",	"bggr10le",
	},

/* 10-bit Bayer packed (legacy and PFNC — viewer unpacks to 16-bit) */
	{
		ARV_PIXEL_FORMAT_BAYER_GR_10_PACKED,
		"video/x-bayer, format=(string)grbg10le",
		"video/x-bayer",	"grbg10le",
	},
	{
		ARV_PIXEL_FORMAT_BAYER_RG_10_PACKED,
		"video/x-bayer, format=(string)rggb10le",
		"video/x-bayer",	"rggb10le",
	},
	{
		ARV_PIXEL_FORMAT_BAYER_GB_10_PACKED,
		"video/x-bayer, format=(string)gbrg10le",
		"video/x-bayer",	"gbrg10le",
	},
	{
		ARV_PIXEL_FORMAT_BAYER_BG_10_PACKED,
		"video/x-bayer, format=(string)bggr10le",
		"video/x-bayer",	"bggr10le",
	},
	{
		ARV_PIXEL_FORMAT_BAYER_GR_10P,
		"video/x-bayer, format=(string)grbg10le",
		"video/x-bayer",	"grbg10le",
	},
	{
		ARV_PIXEL_FORMAT_BAYER_RG_10P,
		"video/x-bayer, format=(string)rggb10le",
		"video/x-bayer",	"rggb10le",
	},
	{
		ARV_PIXEL_FORMAT_BAYER_GB_10P,
		"video/x-bayer, format=(string)gbrg10le",
		"video/x-bayer",	"gbrg10le",
	},
	{
		ARV_PIXEL_FORMAT_BAYER_BG_10P,
		"video/x-bayer, format=(string)bggr10le",
		"video/x-bayer",	"bggr10le",
	},
	/* 12-bit Bayer */
	{
		ARV_PIXEL_FORMAT_BAYER_GR_12,
		"video/x-bayer, format=(string)grbg12le",
		"video/x-bayer",	"grbg12le",
	},
	{
		ARV_PIXEL_FORMAT_BAYER_RG_12,
		"video/x-bayer, format=(string)rggb12le",
		"video/x-bayer",	"rggb12le",
	},
	{
		ARV_PIXEL_FORMAT_BAYER_GB_12,
		"video/x-bayer, format=(string)gbrg12le",
		"video/x-bayer",	"gbrg12le",
	},
	{
		ARV_PIXEL_FORMAT_BAYER_BG_12,
		"video/x-bayer, format=(string)bggr12le",
		"video/x-bayer",	"bggr12le",
	},
		/* 12-bit Bayer packed (mapped to same 12le caps - camera typically sends unpacked anyway) */
	{
		ARV_PIXEL_FORMAT_BAYER_GR_12_PACKED,
		"video/x-bayer, format=(string)grbg12le",
		"video/x-bayer",	"grbg12le",
	},
	{
		ARV_PIXEL_FORMAT_BAYER_RG_12_PACKED,
		"video/x-bayer, format=(string)rggb12le",
		"video/x-bayer",	"rggb12le",
	},
	{
		ARV_PIXEL_FORMAT_BAYER_GB_12_PACKED,
		"video/x-bayer, format=(string)gbrg12le",
		"video/x-bayer",	"gbrg12le",
	},
	{
		ARV_PIXEL_FORMAT_BAYER_BG_12_PACKED,
		"video/x-bayer, format=(string)bggr12le",
		"video/x-bayer",	"bggr12le",
	},
	/* 12-bit Bayer packed (PFNC "p" naming) */
	{
		ARV_PIXEL_FORMAT_BAYER_GR_12P,
		"video/x-bayer, format=(string)grbg12le",
		"video/x-bayer",	"grbg12le",
	},
	{
		ARV_PIXEL_FORMAT_BAYER_RG_12P,
		"video/x-bayer, format=(string)rggb12le",
		"video/x-bayer",	"rggb12le",
		NULL, NULL, 0, 0, 0
	},
	{
		ARV_PIXEL_FORMAT_BAYER_GB_12P,
		"video/x-bayer, format=(string)gbrg12le",
		"video/x-bayer",	"gbrg12le",
		NULL, NULL, 0, 0, 0
	},
	{
		ARV_PIXEL_FORMAT_BAYER_BG_12P,
		"video/x-bayer, format=(string)bggr12le",
		"video/x-bayer",	"bggr12le",
		NULL, NULL, 0, 0, 0
	},
	/* 14-bit Bayer */
	{
		ARV_PIXEL_FORMAT_BAYER_GR_14,
		"video/x-bayer, format=(string)grbg14le",
		"video/x-bayer",	"grbg14le",
	},
	{
		ARV_PIXEL_FORMAT_BAYER_RG_14,
		"video/x-bayer, format=(string)rggb14le",
		"video/x-bayer",	"rggb14le",
	},
	{
		ARV_PIXEL_FORMAT_BAYER_GB_14,
		"video/x-bayer, format=(string)gbrg14le",
		"video/x-bayer",	"gbrg14le",
	},
	{
		ARV_PIXEL_FORMAT_BAYER_BG_14,
		"video/x-bayer, format=(string)bggr14le",
		"video/x-bayer",	"bggr14le",
	},
	{
		ARV_PIXEL_FORMAT_BAYER_GR_14P,
		"video/x-bayer, format=(string)grbg14le",
		"video/x-bayer",	"grbg14le",
		NULL, NULL, 0, 0, 0
	},
	{
		ARV_PIXEL_FORMAT_BAYER_RG_14P,
		"video/x-bayer, format=(string)rggb14le",
		"video/x-bayer",	"rggb14le",
		NULL, NULL, 0, 0, 0
	},
	{
		ARV_PIXEL_FORMAT_BAYER_GB_14P,
		"video/x-bayer, format=(string)gbrg14le",
		"video/x-bayer",	"gbrg14le",
		NULL, NULL, 0, 0, 0
	},
	{
		ARV_PIXEL_FORMAT_BAYER_BG_14P,
		"video/x-bayer, format=(string)bggr14le",
		"video/x-bayer",	"bggr14le",
		NULL, NULL, 0, 0, 0
	},
	{
		ARV_PIXEL_FORMAT_BAYER_GR_16,
		"video/x-bayer, format=(string)grbg16le",
		"video/x-bayer",	"grbg16le",
	},
	{
		ARV_PIXEL_FORMAT_BAYER_RG_16,
		"video/x-bayer, format=(string)rggb16le",
		"video/x-bayer",	"rggb16le",
	},
	{
		ARV_PIXEL_FORMAT_BAYER_GB_16,
		"video/x-bayer, format=(string)gbrg16le",
		"video/x-bayer",	"gbrg16le",
	},
	{
		ARV_PIXEL_FORMAT_BAYER_BG_16,
		"video/x-bayer, format=(string)bggr16le",
		"video/x-bayer",	"bggr16le",
	},

/* The packed non 8bit bayer formats are not supported by gstreamer bayer plugin.
 * They were discussed in bug https://gitlab.freedesktop.org/gstreamer/gst-plugins-bad/-/issues/86, but not implemented. */

	{
		ARV_PIXEL_FORMAT_NV12,
		"video/x-raw, format=(string)NV12",
		"video/x-raw", 		"NV12",
		"video/x-raw-yuv, bpp=(int)12, depth=(int)8",
		"video/x-raw-yuv",	0,	0,	ARV_MAKE_FOURCC ('N','V','1','2')
	},
	{
		ARV_PIXEL_FORMAT_YUV_422_PACKED,
		"video/x-raw, format=(string)UYVY",
		"video/x-raw",		"UYVY",
		"video/x-raw-yuv, format=(fourcc)UYVY",
		"video/x-raw-yuv",	0,	0,	ARV_MAKE_FOURCC ('U','Y','V','Y')
	},
	{
		ARV_PIXEL_FORMAT_YUV_422_YUYV_PACKED,
		"video/x-raw, format=(string)YUY2",
		"video/x-raw", 		"YUY2",
		"video/x-raw-yuv, format=(fourcc)YUYU2",
		"video/x-raw-yuv",	0,	0,	ARV_MAKE_FOURCC ('Y','U','Y','2')
	},
	{
		ARV_PIXEL_FORMAT_YCBCR_422_8_PACKED,
		"video/x-raw, format=(string)YUY2",
		"video/x-raw", 		"YUY2",
		"video/x-raw-yuv, format=(fourcc)YUYU2",
		"video/x-raw-yuv",	0,	0,	ARV_MAKE_FOURCC ('Y','U','Y','2')
	},
	{
		ARV_PIXEL_FORMAT_RGB_8_PACKED,
		"video/x-raw, format=(string)RGB",
		"video/x-raw",		"RGB",
		"video/x-raw-rgb, format=(string)RGB, bpp=(int)24, depth=(int)8",
		"video/x-raw-rgb",	24,	24,	0
	},
	{
		ARV_PIXEL_FORMAT_BGR_8_PACKED,
		"video/x-raw, format=(string)BGR",
		"video/x-raw",		"BGR",
		"video/x-raw-rgb, format=(string)BGR, bpp=(int)24, depth=(int)8",
		"video/x-raw-rgb",	24,	24,	0
        },
	{
		ARV_PIXEL_FORMAT_RGBA_8_PACKED,
		"video/x-raw, format=(string)RGBA",
		"video/x-raw",		"RGBA",
		"video/x-raw-rgba, format=(string)RGBA, bpp=(int)32, depth=(int)8",
		"video/x-raw-rgba",	32,	8,	0
	},
	{
		ARV_PIXEL_FORMAT_RGB_565P,
		"video/x-raw, format=(string)RGB16",
		"video/x-raw",		"RGB16",
		NULL, NULL, 16, 16, 0
	},
	{
		ARV_PIXEL_FORMAT_CUSTOM_YUV_422_YUYV_PACKED,
		"video/x-raw, format=(string)YUY2",
		"video/x-raw",		"YUY2",
		"video/x-raw-yuv, format=(fourcc)YUYU2",
		"video/x-raw-yuv",	0,	0,	ARV_MAKE_FOURCC ('Y','U','Y','2')
	},

	{
		ARV_PIXEL_FORMAT_COORD3D_A_8,
		"video/x-raw, format=(string)GRAY8",
		"video/x-raw", 		"GRAY8",
		"video/x-raw-gray, bpp=(int)8, depth=(int)8",
		"video/x-raw-gray",	8,	8,	0
	},
	{
		ARV_PIXEL_FORMAT_COORD3D_B_8,
		"video/x-raw, format=(string)GRAY8",
		"video/x-raw", 		"GRAY8",
		"video/x-raw-gray, bpp=(int)8, depth=(int)8",
		"video/x-raw-gray",	8,	8,	0
	},
	{
		ARV_PIXEL_FORMAT_COORD3D_C_8,
		"video/x-raw, format=(string)GRAY8",
		"video/x-raw", 		"GRAY8",
		"video/x-raw-gray, bpp=(int)8, depth=(int)8",
		"video/x-raw-gray",	8,	8,	0
	},
	{
		ARV_PIXEL_FORMAT_COORD3D_A_16,
		"video/x-raw, format=(string)GRAY16_LE",
		"video/x-raw",		"GRAY16_LE",
		"video/x-raw-gray, bpp=(int)16, depth=(int)16",
		"video/x-raw-gray",	16,	16,	0
	},
	{
		ARV_PIXEL_FORMAT_COORD3D_B_16,
		"video/x-raw, format=(string)GRAY16_LE",
		"video/x-raw",		"GRAY16_LE",
		"video/x-raw-gray, bpp=(int)16, depth=(int)16",
		"video/x-raw-gray",	16,	16,	0
	},
	{
		ARV_PIXEL_FORMAT_COORD3D_C_16,
		"video/x-raw, format=(string)GRAY16_LE",
		"video/x-raw",		"GRAY16_LE",
		"video/x-raw-gray, bpp=(int)16, depth=(int)16",
		"video/x-raw-gray",	16,	16,	0
	},
};

typedef struct {
	const char *vendor_selection;
	const char *model_selection;
} ArvBigEndianPixelFormatInfos;

/* Some cameras seem to incorrectly transmit multi bytes image data in big endian order, even if GevSCPSBigEndian is not
 * set. In this case, we need to convert the pixel format to a big endian GstCaps. We maintain a list of such cameras
 * here. */

static const ArvBigEndianPixelFormatInfos arv_big_endian_pixel_format_infos[] = {
	{ .vendor_selection = "Point Grey Research", .model_selection = "Blackfly BFLY-PGE-31S4M" },
	{ .vendor_selection = "Point Grey Research", .model_selection = "Blackfly BFLY-PGE-14S2C" }
};

/* Only Mono16 is handled here, as we did not seen other cases of misbehaving devices with other pixel format for now. */

ArvGstCapsInfos big_endian_gst_caps_infos[] = {
	{
		ARV_PIXEL_FORMAT_MONO_16,
		"video/x-raw, format=(string)GRAY16_BE",
		"video/x-raw",		"GRAY16_BE",
		"video/x-raw-gray, bpp=(int)16, depth=(int)16",
		"video/x-raw-gray",	16,	16,	0
	},
};

static gboolean
_use_big_endian_pixel_format (const char *vendor_name,
                              const char *model_name)
{
        guint i;

	for (i = 0; i < G_N_ELEMENTS (arv_big_endian_pixel_format_infos); i++) {
		if ((g_pattern_match_simple (arv_big_endian_pixel_format_infos[i].vendor_selection, vendor_name) == TRUE) &&
		    (g_pattern_match_simple (arv_big_endian_pixel_format_infos[i].model_selection, model_name) == TRUE)) {
			return TRUE;
		}
	}

	return FALSE;
}

static const char *
pixel_format_to_gst_caps_string (ArvPixelFormat pixel_format,
				 const ArvGstCapsInfos *infos,
				 guint n_elements)
{
	while (n_elements > 0) {
		if (infos->pixel_format == pixel_format)
			break;
		infos ++;
		n_elements --;
	}

	if (n_elements == 0) {
		return NULL;
	}

	arv_debug_misc ("[PixelFormat::to_gst_caps_string] 0x%08x -> %s",
		      pixel_format, infos->gst_caps_string);

	return infos->gst_caps_string;
}

/**
 * arv_pixel_format_to_gst_caps_string:
 * @pixel_format: a pixel format
 * Return value: a gstreamer caps string describing the given @pixel_format.
 */

const char *
arv_pixel_format_to_gst_caps_string (ArvPixelFormat pixel_format)
{
	const char *caps_string;

	caps_string = pixel_format_to_gst_caps_string(pixel_format,
						      arv_gst_caps_infos,
						      G_N_ELEMENTS (arv_gst_caps_infos));

	if (caps_string == NULL) {
		arv_warning_misc ("[PixelFormat::to_gst_caps_string] 0x%08x not found", pixel_format);
	}

	return caps_string;
}

#include <stdio.h>

/**
 * arv_pixel_format_to_gst_caps_string_full:
 * @pixel_format: a pixel format
 * @vendor_name: vendor name
 * @model_name: model name
 * Return value: (nullable): a gstreamer caps string describing the given @pixel_format, NULL if not found.
 *
 * The returned caps string defines a little endian pixel format, unless an exception has been detected. In this case, a
 * big endian caps is returned.
 *
 * Since: 0.8.32
 */

const char *
arv_pixel_format_to_gst_caps_string_full (ArvPixelFormat pixel_format,
                                          const char *vendor_name,
                                          const char *model_name)
{
        const char *caps_string;

	caps_string = NULL;

	if (_use_big_endian_pixel_format (vendor_name, model_name))
                caps_string = pixel_format_to_gst_caps_string (pixel_format,
                                                               big_endian_gst_caps_infos,
                                                               G_N_ELEMENTS (big_endian_gst_caps_infos));

	if (caps_string != NULL) {
		return caps_string;
	}

	return arv_pixel_format_to_gst_caps_string (pixel_format);
}

static gboolean
_is_pixel_format_available (ArvPixelFormat pixel_format,
			    const gint64 *available_pixel_formats,
			    guint n_available_pixel_formats)
{
	guint i;

	if (available_pixel_formats == NULL)
		return TRUE;

	for (i = 0; i < n_available_pixel_formats; i++)
		if ((ArvPixelFormat) available_pixel_formats[i] == pixel_format)
			return TRUE;

	return FALSE;
}

/**
 * arv_pixel_format_from_gst_caps_full:
 * @name: a gstreamer caps structure name (e.g. video/x-raw)
 * @format: the caps format field
 * @bpp: bits per pixel, or 0 to ignore
 * @depth: depth, or 0 to ignore
 * @available_pixel_formats: (array length=n_available_pixel_formats) (nullable): a list of available pixel formats,
 * as returned by arv_camera_dup_available_pixel_formats()
 * @n_available_pixel_formats: number of elements in @available_pixel_formats
 *
 * Several pixel formats may be described by the same caps (e.g. YUY2 is used for YUV422_YUYV_Packed,
 * YCbCr422_8_Packed and the custom YUV 422 YUYV format). This function returns the first pixel format matching the
 * caps that is in @available_pixel_formats. If @available_pixel_formats is %NULL, the first pixel format matching the
 * caps is returned, like arv_pixel_format_from_gst_caps().
 *
 * Return value: a matching pixel format, 0 if not found.
 *
 * Since: 0.10
 */

ArvPixelFormat
arv_pixel_format_from_gst_caps_full (const char *name, const char *format, int bpp, int depth,
				     const gint64 *available_pixel_formats,
				     guint n_available_pixel_formats)
{
	unsigned int i;

	g_return_val_if_fail (name != NULL, 0);

	for (i = 0; i < G_N_ELEMENTS (arv_gst_caps_infos); i++) {
		if (strcmp (name, arv_gst_caps_infos[i].name) != 0 ||
		    (depth > 0 && depth != arv_gst_caps_infos[i].depth) ||
		    (bpp > 0 && bpp != arv_gst_caps_infos[i].bpp))
			continue;

		if ((strcmp (name, "video/x-raw") == 0 || strcmp (name, "video/x-bayer") == 0) &&
		    strcmp (format, arv_gst_caps_infos[i].format) == 0 &&
		    _is_pixel_format_available (arv_gst_caps_infos[i].pixel_format,
						available_pixel_formats, n_available_pixel_formats))
			return arv_gst_caps_infos[i].pixel_format;
	}

	return 0;
}

/**
 * arv_pixel_format_from_gst_caps:
 * @name: a gstreamer caps structure name (e.g. video/x-raw)
 * @format: the caps format field
 * @bpp: bits per pixel, or 0 to ignore
 * @depth: depth, or 0 to ignore
 *
 * Several pixel formats may be described by the same caps. See arv_pixel_format_from_gst_caps_full() for a
 * selection restricted to a list of available pixel formats.
 *
 * Return value: the first pixel format matching the caps, 0 if not found.
 */

ArvPixelFormat
arv_pixel_format_from_gst_caps (const char *name, const char *format, int bpp, int depth)
{
	return arv_pixel_format_from_gst_caps_full (name, format, bpp, depth, NULL, 0);
}

const char *
arv_pixel_format_to_gst_0_10_caps_string (ArvPixelFormat pixel_format)
{
	int i;
	const char *caps_string;

	for (i = 0; i < G_N_ELEMENTS (arv_gst_caps_infos); i++)
		if (arv_gst_caps_infos[i].pixel_format == pixel_format)
			break;

	if (i == G_N_ELEMENTS (arv_gst_caps_infos) || arv_gst_caps_infos[i].gst_0_10_caps_string == NULL) {
		arv_warning_misc ("[PixelFormat::to_gst_0_10_caps_string] 0x%08x not found", pixel_format);
		return NULL;
	}

	caps_string = arv_gst_caps_infos[i].gst_0_10_caps_string;
	arv_debug_misc ("[PixelFormat::to_gst_0_10_caps_string] 0x%08x -> %s",
			pixel_format, caps_string);

	return caps_string;
}

ArvPixelFormat
arv_pixel_format_from_gst_0_10_caps (const char *name, int bpp, int depth, guint32 fourcc)
{
	unsigned int i;

	g_return_val_if_fail (name != NULL, 0);

	for (i = 0; i < G_N_ELEMENTS (arv_gst_caps_infos); i++) {
		if (g_strcmp0 (name, arv_gst_caps_infos[i].name_0_10) != 0)
			continue;

		if (strcmp (name, "video/x-raw-yuv") == 0 &&
		    (fourcc <= 0 || fourcc == arv_gst_caps_infos[i].fourcc))
			return arv_gst_caps_infos[i].pixel_format;

		if ((depth <= 0 || depth == arv_gst_caps_infos[i].depth) &&
		    (bpp <= 0 || bpp == arv_gst_caps_infos[i].bpp) &&
		    fourcc == arv_gst_caps_infos[i].fourcc)
			return arv_gst_caps_infos[i].pixel_format;
	}

	return 0;
}

static struct {
	const char *vendor;
	const char *alias;
} vendor_aliases[] = {
	{ "The Imaging Source Europe GmbH",		"TIS"},
	{ "Point Grey Research",			"PointGrey"},
	{ "Lucid Vision Labs",				"LucidVision"},
	{ "New-Imaging-Technologies",			"NIT"}
};

/**
 * arv_vendor_alias_lookup:
 * @vendor: a vendor string
 *
 * Returns: vendor alias string if found, or @vendor if not found.
 *
 * Since: 0.6.0
 */

const char *
arv_vendor_alias_lookup	(const char *vendor)
{
	int i;

	if (vendor == NULL)
		return NULL;

	for (i = 0; i < G_N_ELEMENTS (vendor_aliases); i++)
		if (g_strcmp0 (vendor_aliases[i].vendor, vendor) == 0)
			return vendor_aliases[i].alias;

	return vendor;
}

static struct {
	const char *protocol;
	const char *transport_layer_type;
} arv_protocols[] = {
        { "GigEVision",         "GEV"},
        { "USB3Vision",         "U3V"},
        { "CameraLink",         "CL"},
        { "IIDC1394",           "IIDC"},
        { "USBVideoClass",      "UVC"},
        { "CoaXPress",          "CXP"},
        { "CameraLinkHS",       "CLHS"},
        { "GenericEthernet",    "Ethernet"},
        { "PCIExpress",         "PCI"},
        { "Mixed",              "Mixed"},
        { "Custom",             "Custom"},
};

const char *
arv_protocol_from_transport_layer_type	(const char *transport_layer_type)
{
	int i;

	if (transport_layer_type == NULL)
		return NULL;

	for (i = 0; i < G_N_ELEMENTS (arv_protocols); i++)
		if (g_strcmp0 (arv_protocols[i].transport_layer_type, transport_layer_type) == 0)
			return arv_protocols[i].protocol;

	return "Unknown";
}

const char *
arv_protocol_to_transport_layer_type	(const char *protocol)
{
	int i;

	if (protocol == NULL)
		return NULL;

	for (i = 0; i < G_N_ELEMENTS (arv_protocols); i++)
		if (g_strcmp0 (arv_protocols[i].protocol, protocol) == 0)
			return arv_protocols[i].transport_layer_type;

	return "Custom";
}

const char *
arv_gentl_gc_error_to_string (GC_ERROR error)
{
        switch (error) {
                case GC_ERR_SUCCESS:
                        return "Success";
                case GC_ERR_ERROR:
                        return "Unspecified runtime error";
                case GC_ERR_NOT_INITIALIZED:
                        return "Module or resource not initialized";
                case GC_ERR_NOT_IMPLEMENTED:
                        return "Requested operation not implemented";
                case GC_ERR_RESOURCE_IN_USE:
                        return "Requested resource is already in use";
                case GC_ERR_ACCESS_DENIED:
                        return "Requested operation is not allowed";
                case GC_ERR_INVALID_HANDLE:
                        return "Given handle does not support the operation";
                case GC_ERR_INVALID_ID:
                        return "ID could not be connected to a resource";
                case GC_ERR_NO_DATA:
                        return "The function has no data to work on";
                case GC_ERR_INVALID_PARAMETER:
                        return "One of the parameter given was not valid or out of range";
                case GC_ERR_IO:
                        return "Communication error has occurred";
                case GC_ERR_TIMEOUT:
                        return "An operation’s timeout time expired before it could be completed";
                case GC_ERR_ABORT:
                        return "An operation has been aborted before it could be completed";
                case GC_ERR_INVALID_BUFFER:
                        return "The GenTL Consumer has not announced enough buffers to start the acquisition";
                case GC_ERR_NOT_AVAILABLE:
                        return "Resource or information is not available at a given time in a current state";
                case GC_ERR_INVALID_ADDRESS:
                        return "A given address is out of range or invalid for internal reasons";
                case GC_ERR_BUFFER_TOO_SMALL:
                        return "A provided buffer is too small to receive the expected amount of data";
                case GC_ERR_INVALID_INDEX:
                        return "A provided index referencing a Producer internal object is out of bounds";
                case GC_ERR_PARSING_CHUNK_DATA:
                        return "An error occurred parsing a buffer containing chunk data";
                case GC_ERR_INVALID_VALUE:
                        return "A register write function was trying to write an invalid value";
                case GC_ERR_RESOURCE_EXHAUSTED:
                        return "A requested resource is exhausted";
                case GC_ERR_OUT_OF_MEMORY:
                        return "The system and/or other hardware in the system (frame grabber) ran out of memory";
                case GC_ERR_BUSY:
                        return "The required operation cannot be executed because the responsible module/entity is busy";
                case GC_ERR_CUSTOM_ID:
                        return "Unknown reason";
        }

        return "Unknown reason";
}

/**
 * arv_parse_genicam_url:
 * @url: a genicam data URL
 * @url_length: length of the URL string, -1 if NULL terminated
 * @scheme: (allow-none): placeholder for scheme
 * @authority: (allow-none): placeholder for authority
 * @path: (allow-none): placeholder for path
 * @query: (allow-none): placeholder for query
 * @fragment: (allow-none): placeholder for fragment
 * @address: (allow-none): placeholder for data adress in case of local URL
 * @size: (allow-none): placeholder for data size in case of local URL
 *
 * Parse the Genicam data URL. The URL should at least contain a scheme and a path. If scheme is 'local', the path
 * should also define the Genicam data address and size in the device memory.
 *
 * The placeholder are at least set to %NULL or 0 if they are valid addresses, and set to the corresponding URL part if
 * found in the string. The returned strings must be freed using g_free().
 *
 * Returns: %TRUE if the URL was successfully parsed.
 */

gboolean
arv_parse_genicam_url (const char *url, gssize url_length,
		       char **scheme, char **authority, char **path, char **query, char **fragment,
		       guint64 *address, guint64 *size)
{
	GRegex *regex = NULL;
	GRegex *local_regex = NULL;
	GStrv tokens = NULL;
	GStrv local_tokens = NULL;
	char *l_scheme = NULL;
	char *l_authority = NULL;
	char *l_path = NULL;
	char *l_query = NULL;
	char *l_fragment = NULL;

	if (scheme != NULL)
		*scheme = NULL;
	if (authority != NULL)
		*authority = NULL;
	if (path != NULL)
		*path = NULL;
	if (query != NULL)
		*query = NULL;
	if (fragment != NULL)
		*fragment = NULL;
	if (address != NULL)
		*address = 0;
	if (size != NULL)
		*size = 0;

	g_return_val_if_fail (url != NULL, FALSE);

	/* https://tools.ietf.org/html/rfc3986#appendix-B */
	regex = g_regex_new ("^(([^:\\/?#]+):)?(\\/\\/([^\\/?#]*))?([^?#]*)(\\?([^#]*))?(#(.*))?",G_REGEX_CASELESS, 0, NULL);
	if (regex == NULL)
		return FALSE;

	tokens = g_regex_split_full (regex, url, url_length, 0, 0, 10, NULL);
	g_clear_pointer (&regex, g_regex_unref);

	if (g_strv_length (tokens) < 6 || tokens[5][0] == '\0') {
		g_strfreev (tokens);
		return FALSE;
	}

	l_scheme = tokens[2][0] != '\0' ? tokens[2] : NULL;
	l_authority = tokens[4][0] != '\0' ? tokens[4] : NULL;

	if (g_ascii_strcasecmp (l_scheme, "local") == 0) {
	local_regex = g_regex_new ("(?:\\s*)?(.+);(?:\\s*)?(?:0x)?([0-9:a-f]*);(?:\\s*)?(?:0x)?([0-9:a-f]*)",
                                           G_REGEX_CASELESS, 0, NULL);

		if (local_regex == NULL) {
			g_strfreev (tokens);
			return FALSE;
		}

		local_tokens = g_regex_split (local_regex, tokens[5], 0);
		g_clear_pointer (&local_regex, g_regex_unref);

		if (g_strv_length (local_tokens) < 4) {
			g_strfreev (tokens);
			g_strfreev (local_tokens);
			return FALSE;
		}

		l_path = local_tokens[1];

		if (address != NULL)
			*address = g_ascii_strtoll (local_tokens[2], NULL, 16);
		if (size != NULL)
			*size = g_ascii_strtoll (local_tokens[3], NULL, 16);
	} else {
		l_path = tokens[5];
	}

	if (tokens[6] != NULL && tokens[7] != NULL) {
		l_query = tokens[7][0] != '\0' ? tokens[7] : NULL;

		if (tokens[8] != NULL && tokens[9] != NULL)
			l_fragment = tokens[9][0] != '\0' ? tokens[9] : NULL;
	}

	if (scheme != NULL)
		*scheme = g_strdup( l_scheme);
	if (authority != NULL)
		*authority = g_strdup( l_authority);
	if (path != NULL)
		*path = g_strdup( l_path);
	if (query != NULL)
		*query = g_strdup( l_query);
	if (fragment != NULL)
		*fragment = g_strdup( l_fragment);

	g_strfreev (tokens);
	g_strfreev (local_tokens);

	return TRUE;
}


gint64 arv_monotonic_time_us (void)
{
	 #ifdef G_OS_WIN32
		  static LARGE_INTEGER freq = { .QuadPart = 0 };
		  LARGE_INTEGER t;

		  if (freq.QuadPart == 0) { QueryPerformanceFrequency(&freq); }
		  QueryPerformanceCounter(&t);
		  return (t.QuadPart*1000000) / freq.QuadPart;
	 #else
		  return g_get_monotonic_time();
	 #endif
}

GRegex *
arv_regex_new_from_glob_pattern (const char *glob, gboolean caseless)
{
        GRegex *regex;
	GString *regex_pattern;
	const char *iter;
	char **globs;
	gunichar character;
	unsigned int i;

	g_return_val_if_fail (g_utf8_validate (glob, -1, NULL), NULL);

	regex_pattern = g_string_new ("");

	globs = g_strsplit (glob, "|", -1);

	for (i = 0; globs[i] != NULL; i++) {
		/* Ignore empty strings */
		if (globs[i][0] == '\0')
		    continue;

		if (i > 0)
			g_string_append (regex_pattern, "|^");
		else
			g_string_append (regex_pattern, "^");

		iter = g_strstrip (globs[i]);
		while (iter != NULL && *iter != '\0') {
			character = g_utf8_get_char (iter);
			switch (character) {
				case '\\':
					g_string_append (regex_pattern, "\\\\");
					break;
				case '^':
					g_string_append (regex_pattern, "\\^");
					break;
				case '$':
					g_string_append (regex_pattern, "\\$");
					break;
				case '.':
					g_string_append (regex_pattern, "\\.");
					break;
				case '[':
					g_string_append (regex_pattern, "\\[");
					break;
				case '|':
					g_string_append (regex_pattern, "\\|");
					break;
				case '(':
					g_string_append (regex_pattern, "\\(");
					break;
				case ')':
					g_string_append (regex_pattern, "\\)");
					break;
				case '?':
					g_string_append (regex_pattern, ".");
					break;
				case '*':
					g_string_append (regex_pattern, ".*");
					break;
				case '+':
					g_string_append (regex_pattern, "\\+");
					break;
				case '{':
					g_string_append (regex_pattern, "\\{");
					break;
				default:
					g_string_append_unichar (regex_pattern, character);
					break;
			}
			iter = g_utf8_find_next_char (iter, NULL);
		}

		g_string_append (regex_pattern, "$");
	}

	g_strfreev (globs);

	arv_debug_misc ("Regex '%s' created from glob '%s'", regex_pattern->str, glob);

	regex = g_regex_new (regex_pattern->str, G_REGEX_OPTIMIZE | (caseless ? G_REGEX_CASELESS : 0), 0, NULL);
	g_string_free (regex_pattern, TRUE);

	return regex;
}

char *
arv_g_string_free_and_steal (GString *string)
{
#if GLIB_CHECK_VERSION(2,75,4)
        return g_string_free_and_steal(string);
#else
        char *buffer = string->str;

        g_string_free (string, FALSE);

        return buffer;
#endif
}
