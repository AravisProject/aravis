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

/**
 * SECTION: arvdevice
 * @short_description: Abstract base class for device handling
 *
 * #ArvDevice is an abstract base class for the control of cameras. It provides
 * an easy access to the camera settings, and to its genicam interface for  more
 * advanced uses.
 */

#include <arvdevice.h>
#include <arvdeviceprivate.h>
#include <arveventprivate.h>
#include <arvgc.h>
#include <arvgccommand.h>
#include <arvgcinteger.h>
#include <arvgcfloat.h>
#include <arvgcfeaturenode.h>
#include <arvgcboolean.h>
#include <arvgcenumeration.h>
#include <arvgcregister.h>
#include <arvgcstring.h>
#include <arvgcportprivate.h>
#include <arvgcpropertynode.h>
#include <arvgcstructentrynode.h>
#include <arvstream.h>
#include <arvdebugprivate.h>
#include <string.h>

enum {
	ARV_DEVICE_SIGNAL_CONTROL_LOST,
#if ARAVIS_HAS_EVENT
	ARV_DEVICE_SIGNAL_DEVICE_EVENT,
#endif
	ARV_DEVICE_SIGNAL_LAST
} ArvDeviceSignals;

static guint arv_device_signals[ARV_DEVICE_SIGNAL_LAST] = {0};

GQuark
arv_device_error_quark (void)
{
	return g_quark_from_static_string ("arv-device-error-quark");
}

#define ARV_DEVICE_EVENT_QUEUE_LENGTH_MAX	256

typedef struct {
	GError *init_error;
        GSList *streams;

#if ARAVIS_HAS_EVENT
	GMutex event_mutex;
	GCond event_cond;
	GAsyncQueue *event_queue;
	GThread *event_thread;
	guint64 n_dropped_events;
	gboolean is_disposed;
	gboolean is_in_event_callback;
	ArvDeviceEventCallback event_callback;
	void *event_callback_data;
	GDestroyNotify event_callback_destroy;

	/* Latest event data, indexed by event id. Protected by the Genicam lock. */
	GHashTable *event_data;
#endif
} ArvDevicePrivate;

static void arv_device_initable_iface_init (GInitableIface *iface);

G_DEFINE_ABSTRACT_TYPE_WITH_CODE (ArvDevice, arv_device, G_TYPE_OBJECT,
				  G_ADD_PRIVATE (ArvDevice)
				  G_IMPLEMENT_INTERFACE (G_TYPE_INITABLE, arv_device_initable_iface_init))

/**
 * arv_device_create_stream:
 * @device: a #ArvDevice
 * @callback: (scope notified) (nullable) (closure user_data) (destroy destroy): a frame processing callback
 * @user_data: (allow-none) : user data for @callback
 * @destroy: (nullable): destroy notifier of @user_data
 * @error: return location for a [type@GLib.Error]
 *
 * Creates a new [class@ArvStream] for video stream handling. See
 * [callback@ArvStreamCallback] for details regarding the callback function.
 *
 * Return value: (transfer full): a new [class@ArvStream].
 *
 * Since: 0.10.0
 */

ArvStream *
arv_device_create_stream (ArvDevice *device,
                          ArvStreamCallback callback, void *user_data, GDestroyNotify destroy,
                          GError **error)
{
        ArvDevicePrivate *priv = arv_device_get_instance_private (device);
        ArvStream *stream;
        GWeakRef *stream_weak_ref;

	g_return_val_if_fail (ARV_IS_DEVICE (device), NULL);

	stream = ARV_DEVICE_GET_CLASS (device)->create_stream (device, callback, user_data, destroy, error);

        if (!ARV_IS_STREAM (stream))
                return NULL;

        stream_weak_ref = g_new (GWeakRef, 1);
        g_weak_ref_init (stream_weak_ref, stream);
        priv->streams = g_slist_append (priv->streams, stream_weak_ref);

        return stream;
}

/**
 * arv_device_get_n_stream_channels:
 * @device: a #ArvDevice
 * @error: a #GError placeholder, %NULL to ignore
 *
 * Returns: the number of stream channels.
 *
 * Since: 0.10.0
 */

gint
arv_device_get_n_stream_channels (ArvDevice *device, GError **error)
{
	g_return_val_if_fail (ARV_IS_DEVICE (device), 0);

	if (ARV_DEVICE_GET_CLASS (device)->get_n_stream_channels == NULL)
		return 1;

	return ARV_DEVICE_GET_CLASS (device)->get_n_stream_channels (device, error);
}

/**
 * arv_device_select_stream_channel:
 * @device: a #ArvDevice
 * @channel_id: id of the channel to select
 * @error: a #GError placeholder, %NULL to ignore
 *
 * Selects the stream channel of the next stream created by arv_device_create_stream().
 *
 * Since: 0.10.0
 */

void
arv_device_select_stream_channel (ArvDevice *device, gint channel_id, GError **error)
{
	g_return_if_fail (ARV_IS_DEVICE (device));

	if (ARV_DEVICE_GET_CLASS (device)->select_stream_channel == NULL) {
		if (channel_id != 0)
			g_set_error (error, ARV_DEVICE_ERROR, ARV_DEVICE_ERROR_NO_STREAM_CHANNEL,
				     "Stream channel %d not found", channel_id);
		return;
	}

	ARV_DEVICE_GET_CLASS (device)->select_stream_channel (device, channel_id, error);
}

/**
 * arv_device_get_current_stream_channel:
 * @device: a #ArvDevice
 * @error: a #GError placeholder, %NULL to ignore
 *
 * Returns: the current stream channel id.
 *
 * Since: 0.10.0
 */

gint
arv_device_get_current_stream_channel (ArvDevice *device, GError **error)
{
	g_return_val_if_fail (ARV_IS_DEVICE (device), 0);

	if (ARV_DEVICE_GET_CLASS (device)->get_current_stream_channel == NULL)
		return 0;

	return ARV_DEVICE_GET_CLASS (device)->get_current_stream_channel (device, error);
}

/**
 * arv_device_read_memory:
 * @device: a #ArvDevice
 * @address: memory address
 * @size: (in): number of bytes to read
 * @buffer: (array length=size) (element-type guint8) (out caller-allocates) : a buffer for the storage of the read data
 * @error: a #GError placeholder
 *
 * Reads @size bytes from the device memory.
 *
 * Return value: %TRUE on success, %FALSE if an error occurred
 *
 * Since: 0.2.0
 **/

gboolean
arv_device_read_memory (ArvDevice *device, guint64 address, guint32 size, void *buffer, GError **error)
{
	g_return_val_if_fail (ARV_IS_DEVICE (device), FALSE);
	g_return_val_if_fail (buffer != NULL, FALSE);
	g_return_val_if_fail (size > 0, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	return ARV_DEVICE_GET_CLASS (device)->read_memory (device, address, size, buffer, error);
}

/**
 * arv_device_write_memory:
 * @device: a #ArvDevice
 * @address: memory address
 * @size: size of the content to write buffer
 * @buffer: (array length=size) (element-type guint8): the content to write
 * @error: a #GError placeholder
 *
 * Writes @size bytes to the device memory.
 *
 * Return value: %TRUE on success, %FALSE if an error occurred
 *
 * Since: 0.2.0
 **/

gboolean
arv_device_write_memory (ArvDevice *device, guint64 address, guint32 size, const void *buffer, GError **error)
{
	g_return_val_if_fail (ARV_IS_DEVICE (device), FALSE);
	g_return_val_if_fail (buffer != NULL, FALSE);
	g_return_val_if_fail (size > 0, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	return ARV_DEVICE_GET_CLASS (device)->write_memory (device, address, size, buffer, error);
}

/**
 * arv_device_read_bytes: (rename-to arv_device_read_memory):
 * @device: a #ArvDevice
 * @address: memory address
 * @size: number of bytes to read
 * @error: a #GError placeholder
 *
 * Reads @size bytes from the device memory.
 *
 * Return value: (transfer full): a new [class@Glib.ByteArray), %NULL on error
 *
 * Since: 0.8.36
 **/

GByteArray *
arv_device_read_bytes (ArvDevice *device, guint64 address, guint32 size, GError **error)
{
        void *buffer;
        gboolean success;

	g_return_val_if_fail (ARV_IS_DEVICE (device), NULL);
	g_return_val_if_fail (size > 0, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

        buffer = g_new (guint8, size);

	success = ARV_DEVICE_GET_CLASS (device)->read_memory (device, address, size, buffer, error);

        if (success)
                return g_byte_array_new_take (buffer, size);

        g_free (buffer);
        return NULL;
}

/**
 * arv_device_write_bytes: (rename-to arv_device_write_memory):
 * @device: a #ArvDevice
 * @address: memory address
 * @bytes: (transfer none): the content to write
 * @error: a #GError placeholder
 *
 * Writes bytes to the device memory.
 *
 * Return value: %TRUE on success, %FALSE if an error occurred
 *
 * Since: 0.8.36
 **/

gboolean
arv_device_write_bytes (ArvDevice *device, guint64 address, GByteArray *bytes, GError **error)
{
	g_return_val_if_fail (ARV_IS_DEVICE (device), FALSE);
	g_return_val_if_fail (bytes != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	return ARV_DEVICE_GET_CLASS (device)->write_memory (device, address, bytes->len, bytes->data, error);
}

/**
 * arv_device_read_register:
 * @device: a #ArvDevice
 * @address: register address
 * @value: (out): a placeholder for the read value
 * @error: (out) (allow-none): a #GError placeholder
 *
 * Reads the value of a device register.
 *
 * Return value: (skip): TRUE on success.
 *
 * Since: 0.2.0
 **/

gboolean
arv_device_read_register (ArvDevice *device, guint64 address, guint32 *value, GError **error)
{
	g_return_val_if_fail (ARV_IS_DEVICE (device), FALSE);
	g_return_val_if_fail (value != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	return ARV_DEVICE_GET_CLASS (device)->read_register (device, address, value, error);
}

/**
 * arv_device_write_register:
 * @device: a #ArvDevice
 * @address: the register address
 * @value: value to write
 * @error: (out) (allow-none): a #GError placeholder
 *
 * Writes @value to a device register.
 *
 * Return value: (skip): TRUE on success.
 *
 * Since: 0.2.0
 **/

gboolean
arv_device_write_register (ArvDevice *device, guint64 address, guint32 value, GError **error)
{
	g_return_val_if_fail (ARV_IS_DEVICE (device), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	return ARV_DEVICE_GET_CLASS (device)->write_register (device, address, value, error);
}

#if ARAVIS_HAS_EVENT

static gboolean
_read_event_data (ArvDevice *device, int event_id, guint64 address, guint32 size, void *buffer, GError **error)
{
	ArvDevicePrivate *priv = arv_device_get_instance_private (device);
	const guint8 *data;
	GBytes *bytes;
	gsize data_size;
	gsize copy_size;
	ArvGc *genicam;

	genicam = arv_device_get_genicam (device);
	if (ARV_IS_GC (genicam))
		arv_gc_lock (genicam);
	bytes = g_hash_table_lookup (priv->event_data, GINT_TO_POINTER (event_id));
	if (bytes != NULL)
		g_bytes_ref (bytes);
	if (ARV_IS_GC (genicam))
		arv_gc_unlock (genicam);

	if (bytes == NULL) {
		g_set_error (error, ARV_DEVICE_ERROR, ARV_DEVICE_ERROR_NOT_FOUND,
			     "No data received for event 0x%04x", event_id);
		return FALSE;
	}

	data = g_bytes_get_data (bytes, &data_size);
	if (address >= data_size) {
		g_set_error (error, ARV_DEVICE_ERROR, ARV_DEVICE_ERROR_INVALID_PARAMETER,
			     "Address 0x%" G_GINT64_MODIFIER "x out of event 0x%04x data (size %" G_GSIZE_FORMAT ")",
			     address, event_id, data_size);
		g_bytes_unref (bytes);
		return FALSE;
	}

	/* Missing data at the end of the payload are read as 0 */
	copy_size = MIN (data_size - address, size);
	memcpy (buffer, data + address, copy_size);
	if (copy_size < size)
		memset ((char *) buffer + copy_size, 0, size - copy_size);

	g_bytes_unref (bytes);

	return TRUE;
}

/* Marker used to stop the event thread */
static int _event_thread_stop_marker;

static void
_deliver_event (ArvDevice *device, ArvEvent *event)
{
	ArvDevicePrivate *priv = arv_device_get_instance_private (device);
	ArvDeviceEventCallback event_callback;
	void *event_callback_data;
	ArvGc *genicam;

	/* The event data are read by the Genicam event ports, under the Genicam lock */
	genicam = arv_device_get_genicam (device);
	if (ARV_IS_GC (genicam))
		arv_gc_lock (genicam);
	g_hash_table_replace (priv->event_data, GINT_TO_POINTER (arv_event_get_id (event)),
			      arv_event_get_data (event));
	if (ARV_IS_GC (genicam))
		arv_gc_unlock (genicam);

	g_mutex_lock (&priv->event_mutex);
	event_callback = priv->event_callback;
	event_callback_data = priv->event_callback_data;
	priv->is_in_event_callback = TRUE;
	g_mutex_unlock (&priv->event_mutex);

	if (event_callback != NULL)
		event_callback (event_callback_data, event);

	g_signal_emit (device, arv_device_signals[ARV_DEVICE_SIGNAL_DEVICE_EVENT], 0, event);

	g_mutex_lock (&priv->event_mutex);
	priv->is_in_event_callback = FALSE;
	g_cond_broadcast (&priv->event_cond);
	g_mutex_unlock (&priv->event_mutex);
}

static gpointer
_event_thread (gpointer data)
{
	ArvDevice *device = data;
	ArvDevicePrivate *priv = arv_device_get_instance_private (device);
	GAsyncQueue *queue = g_async_queue_ref (priv->event_queue);

	for (;;) {
		gpointer item;
		gboolean is_disposed;

		item = g_async_queue_pop (queue);
		if (item == &_event_thread_stop_marker)
			break;

		g_mutex_lock (&priv->event_mutex);
		is_disposed = priv->is_disposed;
		g_mutex_unlock (&priv->event_mutex);

		/* Pending events are dropped during the device destruction */
		if (!is_disposed)
			_deliver_event (device, item);

		g_object_unref (item);
	}

	g_async_queue_unref (queue);

	return NULL;
}

/*
 * arv_device_is_event_wanted:
 * @device: a #ArvDevice
 *
 * Returns: %TRUE if an event callback is set, or if a handler is connected to the device-event signal. Can be called
 * from any thread.
 */

gboolean
arv_device_is_event_wanted (ArvDevice *device)
{
	ArvDevicePrivate *priv = arv_device_get_instance_private (device);
	gboolean has_callback;

	g_return_val_if_fail (ARV_IS_DEVICE (device), FALSE);

	g_mutex_lock (&priv->event_mutex);
	has_callback = priv->event_callback != NULL;
	g_mutex_unlock (&priv->event_mutex);

	return has_callback ||
		g_signal_has_handler_pending (device, arv_device_signals[ARV_DEVICE_SIGNAL_DEVICE_EVENT], 0, TRUE);
}

/*
 * arv_device_queue_event:
 * @device: a #ArvDevice
 * @event: (transfer none): a received event
 *
 * Queue an event for delivery by the device event thread. This function is meant to be called by the device
 * implementations, from their receiving thread. It doesn't access the Genicam data, and never blocks, which allows the
 * receiving threads to keep handling their transport protocol while the events are delivered.
 */

void
arv_device_queue_event (ArvDevice *device, ArvEvent *event)
{
	ArvDevicePrivate *priv = arv_device_get_instance_private (device);

	g_return_if_fail (ARV_IS_DEVICE (device));
	g_return_if_fail (ARV_IS_EVENT (event));

	if (!arv_device_is_event_wanted (device))
		return;

	g_mutex_lock (&priv->event_mutex);

	if (priv->is_disposed) {
		g_mutex_unlock (&priv->event_mutex);
		return;
	}

	/* The event thread is only created when needed */
	if (priv->event_thread == NULL)
		priv->event_thread = g_thread_new ("arv_event", _event_thread, device);

	while (g_async_queue_length (priv->event_queue) >= ARV_DEVICE_EVENT_QUEUE_LENGTH_MAX) {
		ArvEvent *dropped_event;

		dropped_event = g_async_queue_try_pop (priv->event_queue);
		if (dropped_event == NULL)
			break;

		g_object_unref (dropped_event);
		priv->n_dropped_events++;
		arv_debug_device ("[Device::queue_event] Event queue full, oldest event dropped (%" G_GUINT64_FORMAT
				  " dropped)", priv->n_dropped_events);
	}

	g_async_queue_push (priv->event_queue, g_object_ref (event));

	g_mutex_unlock (&priv->event_mutex);
}

/**
 * arv_device_set_event_callback:
 * @device: a #ArvDevice
 * @callback: (scope notified) (nullable) (closure user_data) (destroy destroy): an event callback
 * @user_data: (nullable): user data for @callback
 * @destroy: (nullable): destroy notifier of @user_data
 *
 * Sets a callback invoked for each event notification sent by the device.
 *
 * The callback, as the [signal@ArvDevice::device-event] signal, is invoked from an internal thread dedicated to the
 * event delivery, one event at a time. Feature accesses are protected by the Genicam data lock, which makes the event
 * features (for example `EventExposureEndTimestamp`) safe to read from the callback. Use
 * [method@ArvDevice.lock_genicam] in the other threads using the device for the feature access sequences which must
 * not be interleaved with the ones of the callback. The device must not be destroyed from the callback.
 *
 * Events are queued while the callback is running. If the callback is too slow, the oldest events are dropped once the
 * internal queue is full. See [method@ArvDevice.get_n_dropped_events].
 *
 * When this function returns, the previous callback, and the signal handlers for the event being delivered, are not
 * running anymore, and the callback user data can be released, unless the function is called from the event
 * thread itself. It must not be called while holding the Genicam data lock, as the
 * running callback may wait for this lock.
 *
 * Event notifications must also be enabled on the device, see [method@ArvCamera.set_event_notification].
 *
 * Since: 0.10.0
 */

void
arv_device_set_event_callback (ArvDevice *device, ArvDeviceEventCallback callback,
			       void *user_data, GDestroyNotify destroy)
{
	ArvDevicePrivate *priv = arv_device_get_instance_private (device);
	GDestroyNotify old_destroy;
	void *old_user_data;

	g_return_if_fail (ARV_IS_DEVICE (device));

	g_mutex_lock (&priv->event_mutex);

	/* Wait for the end of a running callback, unless called from this callback */
	while (priv->is_in_event_callback && g_thread_self () != priv->event_thread)
		g_cond_wait (&priv->event_cond, &priv->event_mutex);

	old_destroy = priv->event_callback_destroy;
	old_user_data = priv->event_callback_data;

	priv->event_callback = callback;
	priv->event_callback_data = user_data;
	priv->event_callback_destroy = destroy;

	g_mutex_unlock (&priv->event_mutex);

	if (old_destroy != NULL)
		old_destroy (old_user_data);
}

/**
 * arv_device_get_n_dropped_events:
 * @device: a #ArvDevice
 *
 * Returns: the number of events dropped because the event callback, or the event signal handlers, were not fast enough.
 *
 * Since: 0.10.0
 */

guint64
arv_device_get_n_dropped_events (ArvDevice *device)
{
	ArvDevicePrivate *priv = arv_device_get_instance_private (device);
	guint64 n_dropped_events;

	g_return_val_if_fail (ARV_IS_DEVICE (device), 0);

	g_mutex_lock (&priv->event_mutex);
	n_dropped_events = priv->n_dropped_events;
	g_mutex_unlock (&priv->event_mutex);

	return n_dropped_events;
}

/**
 * arv_device_read_event_data:
 * @device: a #ArvDevice
 * @event_id: event id
 * @address: memory address
 * @size: number of bytes to read
 * @buffer: a buffer for the storage of the read data
 * @error: (out) (allow-none): a #GError placeholder
 *
 * Reads the data of a device event.
 *
 * Return value: (skip): TRUE on success.
 *
 * Since: 0.10.0
 **/

gboolean
arv_device_read_event_data (ArvDevice *device, int event_id, guint64 address, guint32 size, void *buffer, GError **error)
{
	g_return_val_if_fail (ARV_IS_DEVICE (device), FALSE);
	g_return_val_if_fail (buffer != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (ARV_DEVICE_GET_CLASS (device)->read_event_data == NULL) {
		g_set_error (error, ARV_GC_ERROR, ARV_GC_ERROR_NO_EVENT_IMPLEMENTATION,
				"Events not implemented");
		return FALSE;
	} else {
		return ARV_DEVICE_GET_CLASS (device)->read_event_data (device, event_id, address, size, buffer, error);
	}
}
#endif

/**
 * arv_device_get_genicam:
 * @device: a #ArvDevice
 *
 * Retrieves the genicam interface of the given device.
 *
 * Return value: (transfer none): the genicam interface.
 *
 * Since: 0.2.0
 */

ArvGc *
arv_device_get_genicam (ArvDevice *device)
{
	g_return_val_if_fail (ARV_IS_DEVICE (device), NULL);

	return ARV_DEVICE_GET_CLASS (device)->get_genicam (device);
}

/**
 * arv_device_get_genicam_xml:
 * @device: a #ArvDevice
 * @size: (out) (allow-none): placeholder for the returned data size (bytes)
 *
 * Gets the Genicam XML data stored in the device memory.
 *
 * Returns: (transfer none): a pointer to the Genicam XML data, owned by the device.
 *
 * Since: 0.2.0
 **/

const char *
arv_device_get_genicam_xml (ArvDevice *device, size_t *size)
{
	g_return_val_if_fail (ARV_IS_DEVICE (device), NULL);
	g_return_val_if_fail (size != NULL, NULL);

	if (ARV_DEVICE_GET_CLASS (device)->get_genicam_xml != NULL)
		return ARV_DEVICE_GET_CLASS (device)->get_genicam_xml (device, size);

	*size = 0;

	return NULL;
}

/**
 * arv_device_create_chunk_parser:
 * @device: a #ArvDevice
 *
 * Create a #ArvChunkParser object, to be used for chunk data extraction from #ArvBuffer.
 *
 * Returns: (transfer full): a new #ArvChunkParser object, NULL on error.
 *
 * Since: 0.4.0
 **/

ArvChunkParser *
arv_device_create_chunk_parser (ArvDevice *device)
{
	const char *xml = NULL;
	gsize size = 0;

	g_return_val_if_fail (ARV_IS_DEVICE (device), NULL);

	xml = arv_device_get_genicam_xml (device, &size);

	return arv_chunk_parser_new (xml, size);
}

/**
 * arv_device_get_feature:
 * @device: a #ArvDevice
 * @feature: feature name
 *
 * Return value: (transfer none): the genicam node corresponding to the feature name, NULL if not found.
 *
 * Since: 0.2.0
 */

ArvGcNode *
arv_device_get_feature (ArvDevice *device, const char *feature)
{
	ArvGc *genicam;

	genicam = arv_device_get_genicam (device);
	g_return_val_if_fail (ARV_IS_GC (genicam), NULL);

	return arv_gc_get_node (genicam, feature);
}

/**
 * arv_device_get_feature_access_mode:
 * @device: a #ArvDevice
 * @feature: feature name
 *
 * Return value: The actual feature access mode, which is a combination of ImposedAccessMode property and actual
 * register access mode.
 *
 * Since: 0.8.22
 */

ArvGcAccessMode
arv_device_get_feature_access_mode (ArvDevice *device, const char *feature)
{
	ArvGcNode* node;

	g_return_val_if_fail (ARV_IS_DEVICE (device), ARV_GC_ACCESS_MODE_UNDEFINED);
	g_return_val_if_fail (feature != NULL, ARV_GC_ACCESS_MODE_UNDEFINED);

	node = arv_device_get_feature (device, feature);
	g_return_val_if_fail (ARV_IS_GC_FEATURE_NODE (node), ARV_GC_ACCESS_MODE_UNDEFINED);
	return arv_gc_feature_node_get_actual_access_mode (ARV_GC_FEATURE_NODE (node));
}

/**
 * arv_device_is_feature_available:
 * @device: a #ArvDevice
 * @feature: feature name
 * @error: a #GError placeholder, %NULL to ignore
 *
 * Return: %TRUE if feature is available, %FALSE if not or on error.
 *
 * Since: 0.8.0
 */

gboolean
arv_device_is_feature_available (ArvDevice *device, const char *feature, GError **error)
{
	ArvGcNode* node;

	g_return_val_if_fail (ARV_IS_DEVICE (device), FALSE);
	g_return_val_if_fail (feature != NULL, FALSE);

	node = arv_device_get_feature (device, feature);
	return ARV_IS_GC_FEATURE_NODE (node) && arv_gc_feature_node_is_available (ARV_GC_FEATURE_NODE (node), error);
}

/**
 * arv_device_is_feature_implemented:
 * @device: a #ArvDevice
 * @feature: feature name
 * @error: a #GError placeholder, %NULL to ignore
 *
 * Return: %TRUE if feature is implemented, %FALSE if not or on error.
 *
 * Since: 0.8.23
 */

gboolean
arv_device_is_feature_implemented (ArvDevice *device, const char *feature, GError **error)
{
	ArvGcNode* node;

	g_return_val_if_fail (ARV_IS_DEVICE (device), FALSE);
	g_return_val_if_fail (feature != NULL, FALSE);

	node = arv_device_get_feature (device, feature);
	return ARV_IS_GC_FEATURE_NODE (node) && arv_gc_feature_node_is_implemented (ARV_GC_FEATURE_NODE (node), error);
}

static ArvGcNode *
_get_feature (ArvDevice *device, GType node_type, const char *feature, GError **error)
{
	ArvGcNode *node;

	g_return_val_if_fail (ARV_IS_DEVICE (device), NULL);
	g_return_val_if_fail (feature != NULL, NULL);

	node = arv_device_get_feature (device, feature);

	if (node == NULL) {
		g_set_error (error, ARV_DEVICE_ERROR, ARV_DEVICE_ERROR_FEATURE_NOT_FOUND,
			     "[%s] Not found", feature);
		return NULL;
	}

	if (!(G_TYPE_CHECK_INSTANCE_TYPE ((node), node_type))) {
		g_set_error (error, ARV_DEVICE_ERROR, ARV_DEVICE_ERROR_WRONG_FEATURE,
			     "[%s:%s] Not a %s", feature, G_OBJECT_TYPE_NAME (node), g_type_name (node_type));
		return NULL;
	}

	return node;
}

/**
 * arv_device_get_feature_representation:
 * @device: a #ArvDevice
 * @feature: feature name
 *
 * Return: enum ArvGcRepresentation, ARV_GC_REPRESENTATION_UNDEFINED if not available.
 *
 * Since: 0.10.0
 */

ArvGcRepresentation
arv_device_get_feature_representation (ArvDevice *device, const char *feature)
{
	ArvGcNode* node;

	g_return_val_if_fail (ARV_IS_DEVICE (device), ARV_GC_REPRESENTATION_UNDEFINED);
	g_return_val_if_fail (feature != NULL, ARV_GC_REPRESENTATION_UNDEFINED);

	node = arv_device_get_feature (device, feature);

	if (ARV_IS_GC_FLOAT(node)) {
		return arv_gc_float_get_representation(ARV_GC_FLOAT(node));
	}else if (ARV_IS_GC_INTEGER(node)){
		return arv_gc_integer_get_representation(ARV_GC_INTEGER (node));
	}

	return ARV_GC_REPRESENTATION_UNDEFINED;
}

/**
 * arv_device_execute_command:
 * @device: a #ArvDevice
 * @feature: feature name
 * @error: a #GError placeholder
 *
 * Execute a genicam command.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.8.0
 */

gboolean
arv_device_execute_command (ArvDevice *device, const char *feature, GError **error)
{
	ArvGcNode *node;
        GError *local_error = NULL;

	node = _get_feature (device, ARV_TYPE_GC_COMMAND, feature, &local_error);
	if (node != NULL)
		arv_gc_command_execute (ARV_GC_COMMAND (node), &local_error);

        if (local_error != NULL) {
                g_propagate_error (error, local_error);
                return FALSE;
        }

        return TRUE;
}

/**
 * arv_device_get_feature_value:
 * @device: a #ArvDevice object
 * @feature: feature name
 * @value: (out): a uninitialized #GValue placeholder
 * @error: a #GError placeholder
 *
 * Get the value of a feature. Enumeration values are returned as strings.
 *
 * Since: 0.8.32
 */

void
arv_device_get_feature_value (ArvDevice *device, const char *feature, GValue *value, GError **error)
{
	ArvGcNode *node;
	GError *local_error = NULL;

	node = arv_device_get_feature (device, feature);

	if (node == NULL) {
		g_set_error (error, ARV_DEVICE_ERROR, ARV_DEVICE_ERROR_FEATURE_NOT_FOUND,
			     "[%s] Not found", feature);
		return;
	}

	if (ARV_IS_GC_FLOAT (node)) {
		g_value_init (value, G_TYPE_DOUBLE);
		g_value_set_double (value, arv_gc_float_get_value (ARV_GC_FLOAT (node), &local_error));
	} else if (ARV_IS_GC_ENUMERATION (node)) {
		// ARV_IS_GC_INTEGER is true for an enum, so keep this before the int
		g_value_init (value, G_TYPE_STRING);
		g_value_set_string (value, arv_gc_enumeration_get_string_value (ARV_GC_ENUMERATION (node), &local_error));
	} else if (ARV_IS_GC_INTEGER (node)) {
		g_value_init (value, G_TYPE_INT64);
		g_value_set_int64 (value, arv_gc_integer_get_value (ARV_GC_INTEGER (node), &local_error));
	} else if (ARV_IS_GC_BOOLEAN (node)) {
		g_value_init (value, G_TYPE_BOOLEAN);
		g_value_set_boolean (value, arv_gc_boolean_get_value (ARV_GC_BOOLEAN (node), &local_error));
	} else if (ARV_IS_GC_STRING (node)) {
		g_value_init (value, G_TYPE_STRING);
		g_value_set_string (value, arv_gc_string_get_value (ARV_GC_STRING (node), &local_error));
	} else {
		g_set_error (error, ARV_DEVICE_ERROR, ARV_DEVICE_ERROR_WRONG_FEATURE,
			     "[%s:%s] Not a feature", feature, G_OBJECT_TYPE_NAME (node));
	}
}

/**
 * arv_device_set_feature_value:
 * @device: a #ArvDevice object
 * @feature: feature name
 * @value: a #GValue
 * @error: a #GError placeholder
 *
 * Set value of a feature.
 *
 * Since: 0.8.32
 */

void
arv_device_set_feature_value (ArvDevice *device, const char *feature, const GValue *value, GError **error)
{
	ArvGcNode *node;
	GValue value_copy = G_VALUE_INIT;
	GError *local_error = NULL;

	node = arv_device_get_feature (device, feature);

	if (node == NULL) {
		g_set_error (error, ARV_DEVICE_ERROR, ARV_DEVICE_ERROR_FEATURE_NOT_FOUND,
			     "[%s] Not found", feature);
		return;
	}

	if (ARV_IS_GC_FLOAT (node)) {
		g_value_init(&value_copy, G_TYPE_DOUBLE);
		if (g_value_transform(value, &value_copy))
			arv_gc_float_set_value (ARV_GC_FLOAT (node), g_value_get_double (&value_copy), &local_error);
		else
			g_set_error (error, ARV_DEVICE_ERROR, ARV_DEVICE_ERROR_WRONG_FEATURE,
				     "[%s:%s] Not a double", feature, G_OBJECT_TYPE_NAME (node));
	} else if (ARV_IS_GC_INTEGER (node)) {
		g_value_init(&value_copy, G_TYPE_INT64);
		if (g_value_transform(value, &value_copy))
			arv_gc_integer_set_value (ARV_GC_INTEGER (node), g_value_get_int64 (&value_copy), &local_error);
		else
			g_set_error (error, ARV_DEVICE_ERROR, ARV_DEVICE_ERROR_WRONG_FEATURE,
				     "[%s:%s] Not an int64", feature, G_OBJECT_TYPE_NAME (node));
	} else if (ARV_IS_GC_BOOLEAN (node)) {
		g_value_init(&value_copy, G_TYPE_BOOLEAN);
		if (g_value_transform(value, &value_copy))
			arv_gc_boolean_set_value (ARV_GC_BOOLEAN (node), g_value_get_boolean (&value_copy), &local_error);
		else
			g_set_error (error, ARV_DEVICE_ERROR, ARV_DEVICE_ERROR_WRONG_FEATURE,
				     "[%s:%s] Not a boolean", feature, G_OBJECT_TYPE_NAME (node));
	} else if (ARV_IS_GC_STRING (node)) {
		g_value_init(&value_copy, G_TYPE_STRING);
		if (g_value_transform(value, &value_copy))
			arv_gc_string_set_value (ARV_GC_STRING (node), g_value_get_string (&value_copy), &local_error);
		else
			g_set_error (error, ARV_DEVICE_ERROR, ARV_DEVICE_ERROR_WRONG_FEATURE,
				     "[%s:%s] Not a string", feature, G_OBJECT_TYPE_NAME (node));
	} else if (ARV_IS_GC_ENUMERATION (node)) {
		if (G_VALUE_HOLDS_STRING (value))
			arv_gc_enumeration_set_string_value (ARV_GC_ENUMERATION (node), g_value_get_string (value), &local_error);
		else {
			g_value_init(&value_copy, G_TYPE_INT64);
			if (g_value_transform(value, &value_copy))
				arv_gc_enumeration_set_int_value (ARV_GC_ENUMERATION (node), g_value_get_int64 (&value_copy), &local_error);
			else
				g_set_error (error, ARV_DEVICE_ERROR, ARV_DEVICE_ERROR_WRONG_FEATURE,
					"[%s:%s] Not a string or int64", feature, G_OBJECT_TYPE_NAME (node));
		}
	} else {
		g_set_error (error, ARV_DEVICE_ERROR, ARV_DEVICE_ERROR_WRONG_FEATURE,
			     "[%s:%s] Not a feature", feature, G_OBJECT_TYPE_NAME (node));
	}
}

/**
 * arv_device_set_boolean_feature_value:
 * @device: a #ArvDevice
 * @feature: feature name
 * @value: feature value
 * @error: a #GError placeholder
 *
 * Set the value of a boolean feature.
 *
 * Since: 0.8.0
 */

void
arv_device_set_boolean_feature_value (ArvDevice *device, const char *feature, gboolean value, GError **error)
{
	ArvGcNode *node;

	node = _get_feature (device, ARV_TYPE_GC_BOOLEAN, feature, error);
	if (node != NULL)
		arv_gc_boolean_set_value (ARV_GC_BOOLEAN (node), value, error);
}

/**
 * arv_device_get_boolean_feature_value:
 * @device: a #ArvDevice
 * @feature: feature name
 * @error: a #GError placeholder
 *
 * Returns: the feature value, %FALSE on error.
 *
 * Since: 0.8.0
 */

gboolean
arv_device_get_boolean_feature_value (ArvDevice *device, const char *feature, GError **error)
{
	ArvGcNode *node;

	node = _get_feature (device, ARV_TYPE_GC_BOOLEAN, feature, error);
	if (node != NULL)
		return arv_gc_boolean_get_value (ARV_GC_BOOLEAN (node), error);

	return FALSE;
}

/**
 * arv_device_get_boolean_feature_value_gi: (rename-to arv_device_get_boolean_feature_value)
 * @device: a #ArvDevice
 * @feature: feature name
 * @value: (out): feature value
 * @error: a #GError placeholder
 *
 * Get the feature value, or %FALSE on error.
 *
 * Since: 0.8.0
 */

void
arv_device_get_boolean_feature_value_gi	(ArvDevice *device, const char *feature, gboolean *value, GError **error)
{
	g_return_if_fail (value != NULL);

	*value = arv_device_get_boolean_feature_value (device, feature, error);
}

/**
 * arv_device_set_string_feature_value:
 * @device: a #ArvDevice
 * @feature: feature name
 * @value: new feature value
 * @error: a #GError placeholder
 *
 * Set the string feature value.
 *
 * Since: 0.8.0
 */

void
arv_device_set_string_feature_value (ArvDevice *device, const char *feature, const char *value, GError **error)
{
	ArvGcNode *node;

	node = _get_feature (device, ARV_TYPE_GC_STRING, feature, error);
	if (node != NULL)
		arv_gc_string_set_value (ARV_GC_STRING (node), value, error);
}

/**
 * arv_device_get_string_feature_value:
 * @device: a #ArvDevice
 * @feature: feature name
 * @error: a #GError placeholder
 *
 * The returned string is owned by the Genicam data. This function is not thread safe, as the string may be changed,
 * or freed, by a feature access from another thread. Use [method@ArvDevice.dup_string_feature_value] instead.
 *
 * Returns: the string feature value, %NULL on error.
 *
 * Since: 0.8.0
 */

const char *
arv_device_get_string_feature_value (ArvDevice *device, const char *feature, GError  **error)
{
	ArvGcNode *node;

	node = _get_feature (device, ARV_TYPE_GC_STRING, feature, error);
	if (node != NULL)
		return arv_gc_string_get_value (ARV_GC_STRING (node), error);

	return NULL;
}

/**
 * arv_device_dup_string_feature_value:
 * @device: a #ArvDevice
 * @feature: feature name
 * @error: a #GError placeholder
 *
 * Thread safe version of [method@ArvDevice.get_string_feature_value].
 *
 * Returns: (transfer full): a newly allocated copy of the string feature value, %NULL on error.
 *
 * Since: 0.10.0
 */

char *
arv_device_dup_string_feature_value (ArvDevice *device, const char *feature, GError **error)
{
	ArvGcNode *node;

	node = _get_feature (device, ARV_TYPE_GC_STRING, feature, error);
	if (node != NULL)
		return arv_gc_string_dup_value (ARV_GC_STRING (node), error);

	return NULL;
}

/**
 * arv_device_lock_genicam:
 * @device: a #ArvDevice
 *
 * Locks the access to the device Genicam data. Each feature access is already protected by this lock, which makes
 * the device safe to use from different threads. This function allows to make a sequence of feature accesses
 * atomic, for example a selector change followed by the access to a selected feature, when the device is also used
 * from another thread.
 *
 * The lock is recursive, and each call must be balanced by a call to [method@ArvDevice.unlock_genicam]. It must not be
 * held while waiting for an internal aravis thread, for example during the destruction of a device or a stream.
 *
 * Since: 0.10.0
 */

void
arv_device_lock_genicam (ArvDevice *device)
{
	ArvGc *genicam;

	g_return_if_fail (ARV_IS_DEVICE (device));

	genicam = arv_device_get_genicam (device);
	g_return_if_fail (ARV_IS_GC (genicam));

	arv_gc_lock (genicam);
}

/**
 * arv_device_unlock_genicam:
 * @device: a #ArvDevice
 *
 * Unlocks the access to the device Genicam data, see [method@ArvDevice.lock_genicam].
 *
 * Since: 0.10.0
 */

void
arv_device_unlock_genicam (ArvDevice *device)
{
	ArvGc *genicam;

	g_return_if_fail (ARV_IS_DEVICE (device));

	genicam = arv_device_get_genicam (device);
	g_return_if_fail (ARV_IS_GC (genicam));

	arv_gc_unlock (genicam);
}

/* Maximum number of node links followed from the event feature to the event port */
#define ARV_DEVICE_EVENT_PORT_SEARCH_DEPTH	4

static gboolean
_find_event_id (ArvGcNode *node, guint depth, guint *event_id)
{
	ArvDomNode *iter;

	if (node == NULL || depth == 0)
		return FALSE;

	if (ARV_IS_GC_PORT (node))
		return arv_gc_port_get_event_id (ARV_GC_PORT (node), event_id);

	/* The port of a struct entry is the one of its parent struct register */
	if (ARV_IS_GC_STRUCT_ENTRY_NODE (node))
		return _find_event_id (ARV_GC_NODE (arv_dom_node_get_parent_node (ARV_DOM_NODE (node))),
				       depth - 1, event_id);

	for (iter = arv_dom_node_get_first_child (ARV_DOM_NODE (node));
	     iter != NULL;
	     iter = arv_dom_node_get_next_sibling (iter)) {
		if (!ARV_IS_GC_PROPERTY_NODE (iter))
			continue;

		switch (arv_gc_property_node_get_node_type (ARV_GC_PROPERTY_NODE (iter))) {
			case ARV_GC_PROPERTY_NODE_TYPE_P_PORT:
			case ARV_GC_PROPERTY_NODE_TYPE_P_FEATURE:
			case ARV_GC_PROPERTY_NODE_TYPE_P_VALUE:
				if (_find_event_id (arv_gc_property_node_get_linked_node (ARV_GC_PROPERTY_NODE (iter)),
						    depth - 1, event_id))
					return TRUE;
				break;
			default:
				break;
		}
	}

	return FALSE;
}

/**
 * arv_device_get_event_id:
 * @device: a #ArvDevice
 * @event_name: an event name, as listed by the EventSelector feature
 * @error: a #GError placeholder, %NULL to ignore
 *
 * Retrieves the identifier of an event, as sent by the device in its event notifications. This identifier is the
 * EventID of the Genicam port giving access to the event data, which is found by following the links of the
 * `Event<name>` feature. The value of the `Event<name>` feature is not always the event identifier, and is only used
 * when no event port is reachable from it.
 *
 * Returns: the event identifier, 0 on error.
 *
 * Since: 0.10.0
 */

guint
arv_device_get_event_id (ArvDevice *device, const char *event_name, GError **error)
{
	ArvGc *genicam;
	ArvGcNode *node;
	GError *local_error = NULL;
	char *name;
	gboolean found = FALSE;
	guint event_id = 0;

	g_return_val_if_fail (ARV_IS_DEVICE (device), 0);
	g_return_val_if_fail (event_name != NULL, 0);
	g_return_val_if_fail (error == NULL || *error == NULL, 0);

	genicam = arv_device_get_genicam (device);
	if (!ARV_IS_GC (genicam)) {
		g_set_error (error, ARV_DEVICE_ERROR, ARV_DEVICE_ERROR_GENICAM_NOT_FOUND, "Genicam data not found");
		return 0;
	}

	name = g_strdup_printf ("Event%s", event_name);

	arv_gc_lock (genicam);

	node = arv_gc_get_node (genicam, name);
	if (node != NULL)
		found = _find_event_id (node, ARV_DEVICE_EVENT_PORT_SEARCH_DEPTH, &event_id);

	/* No event port reachable, fall back to the Event<name> value */
	if (node != NULL && !found && ARV_IS_GC_INTEGER (node)) {
		gint64 value;

		value = arv_gc_integer_get_value (ARV_GC_INTEGER (node), &local_error);
		if (local_error == NULL) {
			event_id = (guint) value;
			found = TRUE;
		}
	}

	arv_gc_unlock (genicam);

	g_free (name);

	if (node == NULL) {
		g_set_error (error, ARV_DEVICE_ERROR, ARV_DEVICE_ERROR_FEATURE_NOT_FOUND,
			     "[%s] Event feature not found", event_name);
		return 0;
	}

	if (local_error != NULL) {
		g_propagate_error (error, local_error);
		return 0;
	}

	if (!found) {
		g_set_error (error, ARV_DEVICE_ERROR, ARV_DEVICE_ERROR_WRONG_FEATURE,
			     "[%s] No event port reachable, and event feature is not an integer", event_name);
		return 0;
	}

	return event_id;
}

/**
 * arv_device_set_integer_feature_value:
 * @device: a #ArvDevice
 * @feature: feature name
 * @value: new feature value
 * @error: a #GError placeholder
 *
 * Set the integer feature value.
 *
 * Since: 0.8.0
 */

void
arv_device_set_integer_feature_value (ArvDevice *device, const char *feature, gint64 value, GError **error)
{
	ArvGcNode *node;

	node = _get_feature (device, ARV_TYPE_GC_INTEGER, feature, error);
	if (node != NULL)
		arv_gc_integer_set_value (ARV_GC_INTEGER (node), value, error);
}

/**
 * arv_device_get_integer_feature_value:
 * @device: a #ArvDevice
 * @feature: feature name
 * @error: a #GError placeholder
 *
 * Returns: the integer feature value, 0 on error.
 *
 * Since: 0.8.0
 */

gint64
arv_device_get_integer_feature_value (ArvDevice *device, const char *feature, GError **error)
{
	ArvGcNode *node;

	node = _get_feature (device, ARV_TYPE_GC_INTEGER, feature, error);
	if (node != NULL)
		return arv_gc_integer_get_value (ARV_GC_INTEGER (node), error);

	return 0;
}

/**
 * arv_device_get_integer_feature_bounds:
 * @device: a #ArvDevice
 * @feature: feature name
 * @min: (out): minimum feature value
 * @max: (out): maximum feature value
 * @error: a #GError placeholder
 *
 * Retrieves feature bounds.
 *
 * Since: 0.8.0
 */

void
arv_device_get_integer_feature_bounds (ArvDevice *device, const char *feature, gint64 *min, gint64 *max, GError **error)
{
	ArvGcNode *node;

	if (min != NULL)
		*min = G_MININT64;
	if (max != NULL)
		*max = G_MAXINT64;

	node = _get_feature (device, ARV_TYPE_GC_INTEGER, feature, error);
	if (node != NULL) {
		GError *local_error = NULL;

		if (min != NULL) {
			gint64 minimum;

			minimum = arv_gc_integer_get_min (ARV_GC_INTEGER (node), &local_error);

			if (local_error != NULL) {
				g_propagate_error (error, local_error);
				return;
			}

			*min = minimum;
		}

		if (max != NULL) {
			gint64 maximum;

			maximum = arv_gc_integer_get_max (ARV_GC_INTEGER (node), &local_error);

			if (local_error != NULL) {
				g_propagate_error (error, local_error);
				return;
			}

			*max = maximum;
		}
	}
}

/**
 * arv_device_get_integer_feature_increment:
 * @device: a #ArvDevice
 * @feature: feature name
 * @error: a #GError placeholder
 *
 * Not all integer features have evenly distributed allowed values, which means the returned increment may not reflect the allowed value
 * set.
 *
 * Returns: feature value increment, or 1 on error.
 *
 * Since: 0.8.0
 */

gint64
arv_device_get_integer_feature_increment (ArvDevice *device, const char *feature, GError **error)
{
	ArvGcNode *node;

	node = _get_feature (device, ARV_TYPE_GC_INTEGER, feature, error);
	if (node != NULL) {
		GError *local_error = NULL;
		gint64 increment;

		increment = arv_gc_integer_get_inc (ARV_GC_INTEGER (node), &local_error);

			if (local_error != NULL) {
				g_propagate_error (error, local_error);
				return 1;
			}

			return increment;
	}

	return 1;
}

/**
 * arv_device_set_float_feature_value:
 * @device: a #ArvDevice
 * @feature: feature name
 * @value: new feature value
 * @error: a #GError placeholder
 *
 * Set the float feature value.
 *
 * Since: 0.8.0
 */

void
arv_device_set_float_feature_value (ArvDevice *device, const char *feature, double value, GError **error)
{
	ArvGcNode *node;

	node = _get_feature (device, ARV_TYPE_GC_FLOAT, feature, error);
	if (node != NULL)
		arv_gc_float_set_value (ARV_GC_FLOAT (node), value, error);
}

/**
 * arv_device_get_float_feature_value:
 * @device: a #ArvDevice
 * @feature: feature name
 * @error: a #GError placeholder
 *
 * Returns: the float feature value, 0.0 on error.
 *
 * Since: 0.8.0
 */

double
arv_device_get_float_feature_value (ArvDevice *device, const char *feature, GError **error)
{
	ArvGcNode *node;

	node = _get_feature (device, ARV_TYPE_GC_FLOAT, feature, error);
	if (node != NULL)
		return  arv_gc_float_get_value (ARV_GC_FLOAT (node), error);

	return 0.0;
}

/**
 * arv_device_get_float_feature_bounds:
 * @device: a #ArvDevice
 * @feature: feature name
 * @min: (out): minimum feature value
 * @max: (out): maximum feature value
 * @error: a #GError placeholder
 *
 * Retrieves feature bounds.
 *
 * Since: 0.8.0
 */

void
arv_device_get_float_feature_bounds (ArvDevice *device, const char *feature, double *min, double *max, GError **error)
{
	ArvGcNode *node;

	if (min != NULL)
		*min = -G_MAXDOUBLE;
	if (max != NULL)
		*max = G_MAXDOUBLE;

	node = _get_feature (device, ARV_TYPE_GC_FLOAT, feature, error);
	if (node != NULL) {
		GError *local_error = NULL;

		if (min != NULL) {
			double minimum;

			minimum = arv_gc_float_get_min (ARV_GC_FLOAT (node), &local_error);

			if (local_error != NULL) {
				g_propagate_error (error, local_error);
				return;
			}

			*min = minimum;
		}

		if (max != NULL) {
			double maximum;

			maximum = arv_gc_float_get_max (ARV_GC_FLOAT (node), &local_error);

			if (local_error != NULL) {
				g_propagate_error (error, local_error);
				return;
			}

			*max = maximum;
		}
	}
}

/**
 * arv_device_get_float_feature_increment:
 * @device: a #ArvDevice
 * @feature: feature name
 * @error: a #GError placeholder
 *
 * Not all float features have evenly distributed allowed values, which means the returned increment may not reflect the allowed value
 * set.
 *
 * Returns: feature value increment, or #G_MINDOUBLE on error.
 *
 * Since: 0.8.16
 */

double
arv_device_get_float_feature_increment (ArvDevice *device, const char *feature, GError **error)
{
	ArvGcNode *node;

	node = _get_feature (device, ARV_TYPE_GC_FLOAT, feature, error);
	if (node != NULL) {
		GError *local_error = NULL;
		double increment;

		increment = arv_gc_float_get_inc (ARV_GC_FLOAT (node), &local_error);

			if (local_error != NULL) {
				g_propagate_error (error, local_error);
				return G_MINDOUBLE;
			}

			return increment;
	}

	return G_MINDOUBLE;
}

/**
 * arv_device_set_register_feature_value:
 * @device: a #ArvDevice
 * @feature: feature name
 * @value: new feature value
 * @error: a #GError placeholder
 *
 * Set the register feature value.
 *
 * Since:
 */

void
arv_device_set_register_feature_value (ArvDevice *device, const char *feature, guint64 length, void* value, GError **error)
{
	ArvGcNode *node;

	node = _get_feature (device, ARV_TYPE_GC_REGISTER, feature, error);
	if (node != NULL)
		arv_gc_register_set (ARV_GC_REGISTER (node), value, length, error);
}

/**
 * arv_device_dup_register_feature_value:
 * @device: a #ArvDevice
 * @feature: feature name
 * @length: (out) (allow-none): register length
 * @error: a #GError placeholder
 *
 * Returns: the register feature content, must be freed using [func@GLib.free].
 *
 * Since: 0.8.31
 */

void *
arv_device_dup_register_feature_value (ArvDevice *device, const char *feature, guint64 *length, GError **error)
{
	ArvGcNode *node;

        if (length != NULL)
                *length = 0;

	node = _get_feature (device, ARV_TYPE_GC_REGISTER, feature, error);
        if (node != NULL)
                return arv_gc_register_dup (ARV_GC_REGISTER(node), length, error);

        return NULL;
}

/**
 * arv_device_dup_available_enumeration_feature_values:
 * @device: an #ArvDevice
 * @feature: feature name
 * @n_values: placeholder for the number of returned values
 * @error: a #GError placeholder
 *
 * Get all the available values of @feature, as integers.
 *
 * Returns: (array length=n_values) (transfer container): a newly created array of 64 bit integers, which must freed after use using g_free,
 * or NULL on error.
 *
 * Since: 0.8.0
 */

gint64 *
arv_device_dup_available_enumeration_feature_values (ArvDevice *device, const char *feature, guint *n_values, GError **error)
{
	ArvGcNode *node;

	if (n_values != NULL)
		*n_values = 0;

	node = _get_feature (device, ARV_TYPE_GC_ENUMERATION, feature, error);
	if (node != NULL)
		return arv_gc_enumeration_dup_available_int_values (ARV_GC_ENUMERATION (node), n_values, error);

	return NULL;
}

/**
 * arv_device_dup_available_enumeration_feature_values_as_strings:
 * @device: an #ArvDevice
 * @feature: feature name
 * @n_values: placeholder for the number of returned values
 * @error: a #GError placeholder
 *
 * Get all the available values of @feature, as strings.
 *
 * Returns: (array length=n_values) (transfer container): a newly created array of const strings, which must freed after use using g_free,
 * or NULL on error.
 *
 * Since: 0.8.0
 */

const char **
arv_device_dup_available_enumeration_feature_values_as_strings (ArvDevice *device, const char *feature, guint *n_values, GError **error)
{
	ArvGcNode *node;

	if (n_values != NULL)
		*n_values = 0;

	node = _get_feature (device, ARV_TYPE_GC_ENUMERATION, feature, error);
	if (node != NULL)
		return arv_gc_enumeration_dup_available_string_values (ARV_GC_ENUMERATION (node), n_values, error);

	return NULL;
}

/**
 * arv_device_dup_available_enumeration_feature_values_as_display_names:
 * @device: an #ArvDevice
 * @feature: feature name
 * @n_values: placeholder for the number of returned values
 * @error: a #GError placeholder
 *
 * Get display names of all the available entries of @feature.
 *
 * Returns: (array length=n_values) (transfer container): a newly created array of const strings, to be freed after use using g_free, or
 * %NULL on error.
 *
 * Since: 0.8.0
 */

const char **
arv_device_dup_available_enumeration_feature_values_as_display_names (ArvDevice *device, const char *feature, guint *n_values, GError **error)
{
	ArvGcNode *node;

	if (n_values != NULL)
		*n_values = 0;

	node = _get_feature (device, ARV_TYPE_GC_ENUMERATION, feature, error);
	if (node != NULL)
		return arv_gc_enumeration_dup_available_display_names (ARV_GC_ENUMERATION (node), n_values, error);

	return NULL;
}

/**
 * arv_device_is_enumeration_entry_available:
 * @device: an #ArvDevice instance
 * @feature: enumeration feature name
 * @entry: entry name
 * @error: a #GError placeholder
 *
 * Returns: %TRUE if the feature and the feature entry are available
 *
 * Since: 0.8.17
 */

gboolean
arv_device_is_enumeration_entry_available (ArvDevice *device, const char *feature, const char *entry, GError **error)
{
        GError *local_error = NULL;
        const char **entries = NULL;
        guint n_entries = 0;
        gboolean is_available = FALSE;
        unsigned int i;

        if (!arv_device_is_feature_available (device, feature, &local_error)) {
                if (local_error != NULL)
                        g_propagate_error (error, local_error);
                return FALSE;
        }

        entries = arv_device_dup_available_enumeration_feature_values_as_strings (device, feature, &n_entries,
                                                                                  &local_error);

        if (local_error != NULL) {
                g_propagate_error (error, local_error);
                return FALSE;
        }

        for (i = 0; i < n_entries && !is_available; i++) {
                if (g_strcmp0 (entry, entries[i]) == 0)
                        is_available = TRUE;
        }
        g_free (entries);

        return is_available;
}

/**
 * arv_device_set_features_from_string:
 * @device: a #ArvDevice
 * @string: a space separated list of features assignments
 * @error: a #GError placeholder, %NULL to ignore
 *
 * Set features from a string containing a list of space separated feature assignments or command names. For example:
 *
 * |[<!-- language="C" -->
 * arv_device_set_features_from_string (device, "Width=256 Height=256 PixelFormat='Mono8' TriggerStart", &error);
 * ]|
 *
 * Since: 0.8.0
 */

gboolean
arv_device_set_features_from_string (ArvDevice *device, const char *string, GError **error)
{
	GMatchInfo *match_info = NULL;
	GError *local_error = NULL;
	GRegex *regex;

	g_return_val_if_fail (ARV_IS_DEVICE (device), FALSE);

	if (string == NULL)
		return TRUE;

	/* The whole list of assignments is atomic */
	arv_device_lock_genicam (device);

	regex = g_regex_new ("((?<Key>[^\\s\"'\\=]+)|\"(?<Key>[^\"]*)\"|'(?<Key>[^']*)')"
			     "(?:\\=((?<Value>[^\\s\"']+)|\"(?<Value>[^\"]*)\"|'(?<Value>[^']*)'))?",
			     G_REGEX_DUPNAMES, 0, NULL);

	if (g_regex_match (regex, string, 0, &match_info)) {
		while (g_match_info_matches (match_info) && local_error == NULL) {
			ArvGcNode *feature;
			char *key = g_match_info_fetch_named (match_info, "Key");
			char *value = g_match_info_fetch_named (match_info, "Value");
                        size_t key_length = key != NULL ? strlen (key) : 0;

                        if (key_length > 4 && key[0] == 'R' && key[1] == '[' && key[key_length - 1] == ']') {
                                char *end;
                                gint64 address;
                                gint64 int_value;

                                address = g_ascii_strtoll (&key[2], &end, 0);
                                if (end == NULL || end != key + key_length -1) {
                                        g_set_error (&local_error,
                                                     ARV_DEVICE_ERROR,
                                                     ARV_DEVICE_ERROR_INVALID_PARAMETER,
                                                     "Invalid address in %s", key);
                                } else {
                                        if (value == NULL || strlen (value) == 0) {
                                                g_set_error (&local_error,
                                                             ARV_DEVICE_ERROR,
                                                             ARV_DEVICE_ERROR_INVALID_PARAMETER,
                                                             "Value not found for %s", key);
                                        } else {
                                                int_value = g_ascii_strtoll (value, &end, 0);
                                                if (end == NULL || end[0] != '\0') {
                                                        g_set_error (&local_error,
                                                                     ARV_DEVICE_ERROR,
                                                                     ARV_DEVICE_ERROR_INVALID_PARAMETER,
                                                                     "Invalid %s value for %s", value, key);
                                                } else {
                                                        arv_device_write_register (device, address, int_value,
                                                                                   &local_error);
                                                }
                                        }
                                }
                        } else {
                                feature = arv_device_get_feature (device, key);
                                if (ARV_IS_GC_FEATURE_NODE (feature)) {
                                        if (ARV_IS_GC_COMMAND (feature)) {
                                                arv_device_execute_command (device, key, &local_error);
                                        } else if (value != NULL) {
                                                arv_gc_feature_node_set_value_from_string (ARV_GC_FEATURE_NODE (feature),
                                                                                           value, &local_error);
                                        } else {
                                                g_set_error (&local_error,
                                                             ARV_DEVICE_ERROR,
                                                             ARV_DEVICE_ERROR_INVALID_PARAMETER,
                                                             "[%s] Require a parameter value to set", key);
                                        }
                                } else
                                        g_set_error (&local_error, ARV_DEVICE_ERROR, ARV_DEVICE_ERROR_FEATURE_NOT_FOUND,
                                                     "[%s] Not found", key);
                        }

			g_free (key);
			g_free (value);

			g_match_info_next (match_info, NULL);
		}
		g_match_info_unref (match_info);
	}

	g_regex_unref (regex);

	arv_device_unlock_genicam (device);

	if (local_error != NULL) {
		g_propagate_error (error, local_error);
		return FALSE;
	}

	return TRUE;
}

/**
 * arv_device_set_register_cache_policy:
 * @device: a #ArvDevice
 * @policy: cache policy
 *
 * Sets the register cache policy.
 *
 * <warning><para>Be aware that some camera may have wrong Cachable properties defined in their Genicam metadata, which
 * may lead to incorrect readouts. Using the debug cache policy, and activating genicam debug output (export
 * ARV_DEBUG=genicam), can help you to check the cache validity. In this mode, every time the cache content is not in
 * sync with the actual register value, a debug message is printed on the console.</para></warning>
 *
 * Since: 0.8.0
 */

void
arv_device_set_register_cache_policy (ArvDevice *device, ArvRegisterCachePolicy policy)
{
	ArvGc *genicam;

	g_return_if_fail (ARV_IS_DEVICE (device));

	genicam = arv_device_get_genicam (device);
	arv_gc_set_register_cache_policy (genicam, policy);
}

/**
 * arv_device_set_range_check_policy:
 * @device: a #ArvDevice
 * @policy: range check policy
 *
 * Sets the range check policy. When enabled, before being set, the value of all nodes with an #ArvGcFloat or
 * #ArvGcInteger interface will be checked against their Min and Max properties.
 *
 * <warning><para>Be aware that some camera may have wrong definition of Min and Max, as this check is defined as not
 * mandatory in the Genicam specification. If this is the case, it will not possible to set the value of the features
 * with faulty Min or Max definition. Range check is disabled by default.</para></warning>
 *
 * Since: 0.8.6
 */

void
arv_device_set_range_check_policy (ArvDevice *device, ArvRangeCheckPolicy policy)
{
	ArvGc *genicam;

	g_return_if_fail (ARV_IS_DEVICE (device));

	genicam = arv_device_get_genicam (device);
	arv_gc_set_range_check_policy (genicam, policy);
}

/**
 * arv_device_set_access_check_policy:
 * @device: a #ArvDevice
 * @policy: access check policy
 *
 * Sets the feature access check policy. When enabled, before being accessed, the actual read/write access of register
 * is checked using AccessMode properties. On some devices, it helps to avoid forbidden writes to registers that may put
 * the device in a bad state.
 *
 * <warning><para>Access check is disabled by default.</para></warning>
 *
 * Since: 0.8.22
 */

void
arv_device_set_access_check_policy (ArvDevice *device, ArvAccessCheckPolicy policy)
{
	ArvGc *genicam;

	g_return_if_fail (ARV_IS_DEVICE (device));

	genicam = arv_device_get_genicam (device);
	arv_gc_set_access_check_policy (genicam, policy);
}

/**
 * arv_device_start_acquisition:
 * @device: a #ArvDevice
 * @error: a #GError placeholder, %NULL to ignore
 *
 * An helper that starts all the streams tied to this device created by arv_device_create_stream() or
 * arv_device_create_stream_full().
 *
 * Returns: %FALSE if on of the stream failed to start.
 *
 * Since: 0.10.0
 */

gboolean
arv_device_start_acquisition (ArvDevice *device, GError **error)
{
        ArvDevicePrivate *priv = arv_device_get_instance_private (device);
        GSList *iter = priv->streams;
        gboolean success = TRUE;

        g_return_val_if_fail (ARV_IS_DEVICE(device), FALSE);

        if (priv->streams == NULL) {
                g_set_error (error, ARV_DEVICE_ERROR, ARV_DEVICE_ERROR_NO_STREAM_CHANNEL,
                             "No stream to start");
                return FALSE;
        }

        iter = priv->streams;
        while (iter != NULL) {
                GWeakRef *stream_weak_ref = iter->data;
                ArvStream *stream = g_weak_ref_get(stream_weak_ref);

                iter = g_slist_next(iter);

                if (stream) {
                        if (!arv_stream_start_acquisition (stream, NULL)) {
                                success = FALSE;
                        }
                        g_object_unref(stream);
                } else {
                        priv->streams = g_slist_remove(priv->streams, stream_weak_ref);
                        g_weak_ref_clear(stream_weak_ref);
                        g_free(stream_weak_ref);
                }
        }

        if (!success)
                g_set_error (error, ARV_DEVICE_ERROR, ARV_DEVICE_ERROR_STREAM_ERROR,
                             "Failed to start one of the device streams");

        return success;
}

/**
 * arv_device_stop_acquisition:
 * @device: a #ArvDevice
 * @error: a #GError placeholder, %NULL to ignore
 *
 * An helper that stops all the stream tied to this device created by arv_device_create_stream() or
 * arv_device_create_stream_full().
 *
 * Returns: %FALSE if on of the stream failed to stop.
 *
 * Since: 0.10.0
 */

gboolean
arv_device_stop_acquisition (ArvDevice *device, GError **error)
{
        ArvDevicePrivate *priv = arv_device_get_instance_private (device);
        GSList *iter = priv->streams;
        gboolean success = TRUE;

        g_return_val_if_fail (ARV_IS_DEVICE(device), FALSE);

        /* Nothing to stop -> success */
        if (priv->streams == NULL)
                return TRUE;

        while (iter != NULL) {
                GWeakRef *stream_weak_ref = iter->data;
                ArvStream *stream = g_weak_ref_get(stream_weak_ref);

                iter = g_slist_next(iter);

                if (stream) {
                        if (!arv_stream_stop_acquisition (stream, error)) {
                                success = FALSE;
                        }
                        g_object_unref(stream);
                } else {
                        priv->streams = g_slist_remove (priv->streams, stream_weak_ref);
                        g_weak_ref_clear (stream_weak_ref);
                        g_free (stream_weak_ref);
                }
        }

        if (!success)
                g_set_error (error, ARV_DEVICE_ERROR, ARV_DEVICE_ERROR_STREAM_ERROR,
                             "Failed to stop one of the device streams");

        return success;
}

void
arv_device_emit_control_lost_signal (ArvDevice *device)
{
	g_return_if_fail (ARV_IS_DEVICE (device));

	g_signal_emit (device, arv_device_signals[ARV_DEVICE_SIGNAL_CONTROL_LOST], 0);
}

void arv_device_take_init_error (ArvDevice *device, GError *error)
{
	ArvDevicePrivate *priv = arv_device_get_instance_private (device);

	g_return_if_fail (ARV_IS_DEVICE (device));

	g_clear_error (&priv->init_error);
	priv->init_error = error;
}

static void
arv_device_init (ArvDevice *device)
{
#if ARAVIS_HAS_EVENT
	ArvDevicePrivate *priv = arv_device_get_instance_private (device);

	g_mutex_init (&priv->event_mutex);
	g_cond_init (&priv->event_cond);
	priv->event_queue = g_async_queue_new_full (g_object_unref);
	priv->event_data = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL,
						  (GDestroyNotify) g_bytes_unref);
#endif
}

static void
arv_device_dispose (GObject *object)
{
#if ARAVIS_HAS_EVENT
	ArvDevicePrivate *priv = arv_device_get_instance_private (ARV_DEVICE (object));
	GDestroyNotify destroy;
	GThread *event_thread;
	void *user_data;

	/* Stop the event thread. Events queued after this point are ignored. */
	g_mutex_lock (&priv->event_mutex);
	priv->is_disposed = TRUE;
	event_thread = priv->event_thread;
	priv->event_thread = NULL;
	g_mutex_unlock (&priv->event_mutex);

	if (event_thread != NULL) {
		g_async_queue_push (priv->event_queue, &_event_thread_stop_marker);
		if (event_thread == g_thread_self ()) {
			g_critical ("[Device::dispose] Device destroyed from its event callback");
			g_thread_unref (event_thread);
		} else
			g_thread_join (event_thread);
	}

	g_mutex_lock (&priv->event_mutex);
	destroy = priv->event_callback_destroy;
	user_data = priv->event_callback_data;
	priv->event_callback = NULL;
	priv->event_callback_data = NULL;
	priv->event_callback_destroy = NULL;
	g_mutex_unlock (&priv->event_mutex);

	if (destroy != NULL)
		destroy (user_data);
#endif

	G_OBJECT_CLASS (arv_device_parent_class)->dispose (object);
}

static void
arv_device_finalize (GObject *object)
{
	ArvDevicePrivate *priv = arv_device_get_instance_private (ARV_DEVICE (object));
        GSList *iter;

	g_clear_error (&priv->init_error);

#if ARAVIS_HAS_EVENT
	g_clear_pointer (&priv->event_queue, g_async_queue_unref);
	g_clear_pointer (&priv->event_data, g_hash_table_unref);
	g_cond_clear (&priv->event_cond);
	g_mutex_clear (&priv->event_mutex);
#endif

        for (iter = priv->streams; iter != NULL; iter= iter->next) {
                g_weak_ref_clear(iter->data);
                g_free (iter->data);
        }
        g_slist_free(priv->streams);

	G_OBJECT_CLASS (arv_device_parent_class)->finalize (object);
}

static void
arv_device_class_init (ArvDeviceClass *device_class)
{
	GObjectClass *object_class = G_OBJECT_CLASS (device_class);

	object_class->dispose = arv_device_dispose;
	object_class->finalize = arv_device_finalize;

#if ARAVIS_HAS_EVENT
	device_class->read_event_data = _read_event_data;
#endif

	/**
	 * ArvDevice::control-lost:
	 * @device:a #ArvDevice
	 *
	 * Signal that the control of the device is lost.
	 *
	 * This signal may be emited from a thread different than the main one,
	 * so please take care to shared data access from the callback.
	 *
	 * Since: 0.2.0
	 */

	arv_device_signals[ARV_DEVICE_SIGNAL_CONTROL_LOST] =
		g_signal_new ("control-lost",
			      G_TYPE_FROM_CLASS (device_class),
			      G_SIGNAL_RUN_LAST,
			      G_STRUCT_OFFSET (ArvDeviceClass, control_lost),
			      NULL, NULL,
			      g_cclosure_marshal_VOID__VOID, G_TYPE_NONE, 0, G_TYPE_NONE);

#if ARAVIS_HAS_EVENT
	/**
	 * ArvDevice::device-event:
	 * @device: a #ArvDevice
	 * @event: the received #ArvEvent
	 *
	 * Signal an event notification from the device.
	 *
	 * This signal is emitted from an internal thread dedicated to the event delivery, after the invocation of the
	 * callback set using [method@ArvDevice.set_event_callback]. Genicam event features can be read from the signal
	 * handlers, as feature accesses are protected by the Genicam data lock.
	 *
	 * Since: 0.10.0
	 */

	arv_device_signals[ARV_DEVICE_SIGNAL_DEVICE_EVENT] =
		g_signal_new ("device-event",
			      G_TYPE_FROM_CLASS (device_class),
			      G_SIGNAL_RUN_LAST,
			      G_STRUCT_OFFSET (ArvDeviceClass, device_event),
			      NULL, NULL,
			      g_cclosure_marshal_VOID__OBJECT, G_TYPE_NONE, 1, ARV_TYPE_EVENT);
#endif
}

static gboolean
arv_device_initable_init (GInitable     *initable,
			  GCancellable  *cancellable,
			  GError       **error)
{
	ArvDevicePrivate *priv = arv_device_get_instance_private (ARV_DEVICE (initable));

	g_return_val_if_fail (ARV_IS_DEVICE (initable), FALSE);

	if (cancellable != NULL)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
				     "Cancellable initialization not supported");
		return FALSE;
	}

	if (priv->init_error) {
		if (error != NULL)
			*error = g_error_copy (priv->init_error);
		return FALSE;
	}

	/* The Genicam DOM tree is read only once the device is created, which makes its read accessors thread safe */
	if (ARV_IS_GC (arv_device_get_genicam (ARV_DEVICE (initable))))
		arv_dom_document_set_write_lock (ARV_DOM_DOCUMENT (arv_device_get_genicam (ARV_DEVICE (initable))), TRUE);

	return TRUE;
}

static void
arv_device_initable_iface_init (GInitableIface *iface)
{
	iface->init = arv_device_initable_init;
}
