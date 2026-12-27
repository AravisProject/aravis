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

#ifndef ARV_GC_PRIVATE_H
#define ARV_GC_PRIVATE_H

#include <arvgc.h>

/* Copy of a device register, shared by the nodes of a port. A write only node has its own. */
typedef struct {
	gboolean valid;
	ArvGcNode *writer;	/* Node that has written data, %NULL if it was read from the device */
	void *data;
} ArvGcRegisterCache;

ArvGcRegisterCache *       arv_gc_get_register_cache               (ArvGc *genicam, ArvGcNode *owner,
                                                                    gint64 address, gint64 length);
ARV_API guint64            arv_gc_register_cache_error_add         (ArvGc *genicam, guint64 n_errors);

#endif
