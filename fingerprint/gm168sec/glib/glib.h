/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * The part of GLib that milan/ uses, for Android, which has none. Written from GLib's documentation; it behaves like GLib with these
 * differences: one thread only, a GError's domain is always 1, failed g_return_* checks are silent, and asking for 0 bytes gives a pointer.
 * As in GLib, g_malloc and what is built on it end the program when there is no memory left; g_try_* return NULL.
 */
#ifndef DESSERT_GLIB_H
#define DESSERT_GLIB_H

#include <endian.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef char gchar;
typedef int gint, gboolean;
typedef unsigned int guint;
typedef size_t gsize;
typedef uint8_t guint8;
typedef uint16_t guint16;
typedef int32_t gint32;
typedef uint32_t guint32, GQuark;
typedef uint64_t guint64;
typedef void *gpointer;
typedef const void *gconstpointer;
typedef void (*GDestroyNotify)(gpointer);

#define FALSE 0
#define TRUE 1
#define G_MAXUINT UINT_MAX
#define G_MAXSIZE SIZE_MAX
#undef MAX
#undef MIN
#define MAX(a, b) ((a) < (b) ? (b) : (a))
#define MIN(a, b) ((b) < (a) ? (b) : (a))
#define GUINT32_TO_LE(value) htole32(value)
#define G_N_ELEMENTS(array) (sizeof(array) / sizeof *(array))
#define G_ALIGNOF(type) _Alignof(type)
#define G_STRUCT_OFFSET(type, member) offsetof(type, member)
#define G_STATIC_ASSERT(condition) _Static_assert(condition, #condition)
#define g_return_if_fail(condition) do { if (!(condition)) return; } while (0)
#define g_return_val_if_fail(condition, value) do { if (!(condition)) return (value); } while (0)

/* memory */
static inline gpointer g_try_malloc0(gsize size) { return calloc(1, size + !size); }
static inline gpointer g_try_malloc(gsize size) { return malloc(size + !size); }
static inline gpointer g_or_end(gpointer memory) { if (!memory) abort(); return memory; }
static inline gpointer g_malloc0(gsize size) { return g_or_end(g_try_malloc0(size)); }
static inline gpointer g_malloc(gsize size) { return g_or_end(g_try_malloc(size)); }
static inline void g_free(gpointer memory) { free(memory); }
static inline gpointer g_memdup2(gconstpointer from, gsize size)
{
	return from ? memcpy(g_malloc(size), from, size) : NULL;
}
/* calloc looks after a product that is too large */
#define g_try_new0(type, count) ((type *)calloc((count) + !(count), sizeof(type)))
#define g_new0(type, count) ((type *)g_or_end(g_try_new0(type, count)))
#define g_new(type, count) g_new0(type, count)

/* variables that clean up after themselves */
static inline void g_autofree_end(void *variable) { free(*(void **)variable); }
#define g_autofree __attribute__((cleanup(g_autofree_end)))
#define g_autoptr(type) __attribute__((cleanup(g_autoptr_end_##type))) type *
#define G_DEFINE_AUTOPTR_CLEANUP_FUNC(type, end) \
	static inline void g_autoptr_end_##type(type **variable) { if (*variable) end(*variable); }
#define g_steal_pointer(variable) \
	({ __typeof__(variable) _from = (variable); __typeof__(*_from) _stolen = *_from; *_from = NULL; _stolen; })
#define g_clear_pointer(variable, end) \
	do { __typeof__(variable) _from = (variable); __typeof__(*_from) _old = *_from; *_from = NULL; if (_old) end(_old); } while (0)

/* bytes that several hold and nobody changes */
typedef struct { gpointer data; gsize size; guint holders; } GBytes;
static inline GBytes *g_bytes_new_take(gpointer data, gsize size)
{
	GBytes *bytes = g_malloc(sizeof *bytes);
	*bytes = (GBytes) { data, size, 1 };
	return bytes;
}
static inline GBytes *g_bytes_new(gconstpointer data, gsize size) { return g_bytes_new_take(g_memdup2(data, size), size); }
static inline GBytes *g_bytes_ref(GBytes *bytes) { if (bytes) bytes->holders++; return bytes; }
static inline void g_bytes_unref(GBytes *bytes)
{
	if (!bytes || --bytes->holders)
		return;
	free(bytes->data);
	free(bytes);
}
static inline gsize g_bytes_get_size(const GBytes *bytes) { return bytes ? bytes->size : 0; }
static inline gconstpointer g_bytes_get_data(const GBytes *bytes, gsize *size)
{
	if (size)
		*size = g_bytes_get_size(bytes);
	return bytes ? bytes->data : NULL;
}
static inline gboolean g_bytes_equal(const GBytes *a, const GBytes *b)
{
	return a == b || (a && b && a->size == b->size && (!a->size || !memcmp(a->data, b->data, a->size)));
}
G_DEFINE_AUTOPTR_CLEANUP_FUNC(GBytes, g_bytes_unref)

/* a list of pointers */
typedef struct { gpointer *pdata; guint len, room; GDestroyNotify end; } GPtrArray;
#define g_ptr_array_index(array, index) ((array)->pdata[index])
static inline GPtrArray *g_ptr_array_new_with_free_func(GDestroyNotify end)
{
	GPtrArray *array = g_new0(GPtrArray, 1);
	array->end = end;
	return array;
}
static inline void g_ptr_array_add(GPtrArray *array, gpointer item)
{
	if (array->len == array->room) {
		array->room += array->room / 2 + 4;
		array->pdata = g_or_end(realloc(array->pdata, array->room * sizeof *array->pdata));
	}
	array->pdata[array->len++] = item;
}
static inline void g_ptr_array_unref(GPtrArray *array)
{
	while (array->len--)
		if (array->end && array->pdata[array->len])
			array->end(array->pdata[array->len]);
	free(array->pdata);
	free(array);
}

/* errors */
typedef struct { GQuark domain; gint code; gchar *message; } GError;
#define G_DEFINE_QUARK(name, function) GQuark function##_quark(void) { return 1; }
static inline GError *g_error_new_literal(GQuark domain, gint code, const gchar *message)
{
	GError *error = g_malloc(sizeof *error);
	*error = (GError) { domain, code, g_memdup2(message, strlen(message) + 1) };
	return error;
}
static inline void g_clear_error(GError **error)
{
	if (!error || !*error)
		return;
	free((*error)->message);
	free(*error);
	*error = NULL;
}
static inline void g_set_error_literal(GError **error, GQuark domain, gint code, const gchar *message)
{
	if (error)
		*error = g_error_new_literal(domain, code, message);
}

#endif
