/* SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <string.h>

#include <libsecret/secret.h>

#include "dynamic_library.h"
#include "st_secret_internal.h"

#ifndef ST_SECRET_LIBRARY
 #define ST_SECRET_LIBRARY "secret-1"
#endif

/* Resolve dependencies through the libsecret handle. No GType macros or
 * GLib inline helpers here: they would introduce direct link references. */
#define IMPORTS(X)                                                                                               \
	X(GCancellable *, g_cancellable_new, (void))                                                             \
	X(void, g_cancellable_cancel, (GCancellable *))                                                          \
	X(void, g_object_unref, (gpointer))                                                                      \
	X(void, g_free, (gpointer))                                                                              \
	X(void, g_error_free, (GError *))                                                                        \
	X(void, g_list_free_full, (GList *, GDestroyNotify))                                                     \
	X(GHashTable *, g_hash_table_new, (GHashFunc, GEqualFunc))                                               \
	X(gboolean, g_hash_table_insert, (GHashTable *, gpointer, gpointer))                                     \
	X(gpointer, g_hash_table_lookup, (GHashTable *, gconstpointer))                                          \
	X(void, g_hash_table_unref, (GHashTable *))                                                              \
	X(guint, g_str_hash, (gconstpointer))                                                                    \
	X(gboolean, g_str_equal, (gconstpointer, gconstpointer))                                                 \
	X(const gchar *, g_dbus_proxy_get_object_path, (GDBusProxy *))                                           \
	X(SecretService *, secret_service_get_sync, (SecretServiceFlags, GCancellable *, GError **))             \
	X(GList *, secret_service_search_sync,                                                                   \
	    (SecretService *, const SecretSchema *, GHashTable *, SecretSearchFlags, GCancellable *, GError **)) \
	X(gint, secret_service_unlock_sync, (SecretService *, GList *, GCancellable *, GList **, GError **))     \
	X(SecretCollection *, secret_collection_for_alias_sync,                                                  \
	    (SecretService *, const gchar *, SecretCollectionFlags, GCancellable *, GError **))                  \
	X(SecretItem *, secret_item_create_sync,                                                                 \
	    (SecretCollection *, const SecretSchema *, GHashTable *, const gchar *, SecretValue *,               \
		SecretItemCreateFlags, GCancellable *, GError **))                                               \
	X(gboolean, secret_item_get_locked, (SecretItem *))                                                      \
	X(GHashTable *, secret_item_get_attributes, (SecretItem *))                                              \
	X(gchar *, secret_item_get_label, (SecretItem *))                                                        \
	X(gboolean, secret_item_load_secret_sync, (SecretItem *, GCancellable *, GError **))                     \
	X(SecretValue *, secret_item_get_secret, (SecretItem *))                                                 \
	X(gboolean, secret_item_set_secret_sync, (SecretItem *, SecretValue *, GCancellable *, GError **))       \
	X(SecretValue *, secret_value_new, (const gchar *, gssize, const gchar *))                               \
	X(const gchar *, secret_value_get, (SecretValue *, gsize *))                                             \
	X(void, secret_value_unref, (SecretValue *))

#define DECLARE(ret, name, args) ret(*name) args;

static struct {
	IMPORTS(DECLARE)
} api;

static st_once_flag_t once = ST_ONCE_FLAG_INIT;
static bool           available;

static void
load(void)
{
#define BIND(ret, name, args) {#name, &api.name, sizeof(api.name)},
	const struct dynamic_library_import imports[] = {IMPORTS(BIND)};
	const char                         *names[]   = {ST_SECRET_LIBRARY};
	available = dynamic_library_bind(names, 1, 0, imports, sizeof(imports) / sizeof(*imports));
}

void
st_secret_backend_cancel(struct st_secret_job *job)
{
	st_mutex_lock(&job->mutex);
	if (job->cancel_handle)
		api.g_cancellable_cancel(job->cancel_handle);
	st_mutex_unlock(&job->mutex);
}

static int
use_item(struct st_secret_job *job, SecretService *service, SecretItem *item, GCancellable *cancel,
    SecretValue *replacement)
{
	if (api.secret_item_get_locked(item)) {
		GList one = {.data = item};
		if (api.secret_service_unlock_sync(service, &one, cancel, NULL, NULL) < 1)
			return IO_ERROR_PERMISSION_DENIED;
	}
	if (replacement && !api.secret_item_set_secret_sync(item, replacement, cancel, NULL))
		return IO_ERROR_IO;
	if (!api.secret_item_load_secret_sync(item, cancel, NULL))
		return IO_ERROR_PERMISSION_DENIED;
	SecretValue *value = api.secret_item_get_secret(item);
	if (!value)
		return IO_ERROR_PERMISSION_DENIED;
	gsize       length = 0;
	const char *data   = api.secret_value_get(value, &length);
	int         status = st_secret_accept(job, data, length);
	api.secret_value_unref(value);
	return status;
}

static int
lookup(struct st_secret_job *job, SecretService *service, GCancellable *cancel, GHashTable *attrs,
    SecretValue *replacement)
{
	GError *error   = NULL;
	GList  *matches = api.secret_service_search_sync(service, NULL, attrs, SECRET_SEARCH_ALL, cancel, &error);
	if (error) {
		api.g_error_free(error);
		return IO_ERROR_IO;
	}
	int status = job->action == ST_SECRET_LIST ? 0 : IO_ERROR_NOT_FOUND;
	for (GList *node = matches; node; node = node->next) {
		SecretItem *item     = node->data;
		const char *path     = api.g_dbus_proxy_get_object_path((GDBusProxy *)item);
		GHashTable *metadata = api.secret_item_get_attributes(item);
		const char *protocol = api.g_hash_table_lookup(metadata, "protocol");
		const char *port     = api.g_hash_table_lookup(metadata, "port");
		const char *role     = api.g_hash_table_lookup(metadata, "syncterm-role");
		bool        eligible = !role || !strcmp(role, job->system ? "system" : "login");
		char        id[1024], label[512];
		int   n = snprintf(id, sizeof(id), "%s:%s:%s", path, protocol ? protocol : "", port ? port : "");
		char *title = api.secret_item_get_label(item);
		snprintf(label, sizeof(label), "%s %s  %s", protocol ? protocol : "", port ? port : "",
		    title ? title : path);
		(api.g_free)(title);
		api.g_hash_table_unref(metadata);
		if (!eligible || n < 0 || (size_t)n >= sizeof(id))
			continue;
		if (job->action == ST_SECRET_LIST) {
			status = st_secret_add(job, id, label);
			if (status)
				break;
		}
		else if (!strcmp(job->id, id)) {
			status = use_item(job, service, item, cancel, replacement);
			if (!status && replacement)
				status = st_secret_add(job, id, label);
			break;
		}
	}
	api.g_list_free_full(matches, api.g_object_unref);
	return status;
}

static int
create_item(struct st_secret_job *job, SecretService *service, GCancellable *cancel, GHashTable *attrs,
    SecretValue *replacement)
{
	SecretCollection *collection =
	    api.secret_collection_for_alias_sync(service, "default", SECRET_COLLECTION_NONE, cancel, NULL);
	if (!collection)
		return IO_ERROR_NOT_FOUND;
	char port[8], label[320];
	snprintf(port, sizeof(port), "%u", job->port);
	if (*job->entry)
		snprintf(label, sizeof(label), "SyncTERM %s (%s%s)", job->entry, job->protocol,
		    job->system ? " system" : "");
	else
		snprintf(label, sizeof(label), "%s@%s (%s:%s%s)", job->user, job->host, job->protocol, port,
		    job->system ? " system" : "");
	api.g_hash_table_insert(attrs, "protocol", (void *)job->protocol);
	api.g_hash_table_insert(attrs, "port", port);
	api.g_hash_table_insert(attrs, "syncterm-role", job->system ? "system" : "login");
	SecretItem *item = api.secret_item_create_sync(collection, NULL, attrs, label, replacement,
	    SECRET_ITEM_CREATE_NONE, cancel, NULL);
	api.g_object_unref(collection);
	if (!item)
		return IO_ERROR_IO;
	char id[1024];
	snprintf(id, sizeof(id), "%s:%s:%s", api.g_dbus_proxy_get_object_path((GDBusProxy *)item), job->protocol,
	    port);
	int status = use_item(job, service, item, cancel, NULL);
	if (!status)
		status = st_secret_add(job, id, label);
	api.g_object_unref(item);
	return status;
}

int
st_secret_backend(struct st_secret_job *job)
{
	st_call_once(&once, load);
	if (!available)
		return IO_ERROR_NOT_SUPPORTED;
	GCancellable *cancel = api.g_cancellable_new();
	st_mutex_lock(&job->mutex);
	job->cancel_handle = cancel;
	st_mutex_unlock(&job->mutex);
	if (atomic_load(&job->cancelled))
		api.g_cancellable_cancel(cancel);
	SecretService *service = api.secret_service_get_sync(SECRET_SERVICE_OPEN_SESSION, cancel, NULL);
	int            status  = IO_ERROR_NOT_CONNECTED;
	if (service) {
		GHashTable *attrs = api.g_hash_table_new(api.g_str_hash, api.g_str_equal);
		if (*job->entry) {
			api.g_hash_table_insert(attrs, "application", "SyncTERM");
			api.g_hash_table_insert(attrs, "syncterm-entry", job->entry);
			api.g_hash_table_insert(attrs, "syncterm-service", job->service);
		}
		else {
			api.g_hash_table_insert(attrs, "server", job->host);
			api.g_hash_table_insert(attrs, "user", job->user);
		}
		SecretValue *replacement =
		    job->action == ST_SECRET_WRITE ? api.secret_value_new(job->input, -1, "text/plain") : NULL;
		if (replacement && !*job->id)
			status = create_item(job, service, cancel, attrs, replacement);
		else
			status = lookup(job, service, cancel, attrs, replacement);
		if (replacement)
			api.secret_value_unref(replacement);
		api.g_hash_table_unref(attrs);
		api.g_object_unref(service);
	}
	st_mutex_lock(&job->mutex);
	job->cancel_handle = NULL;
	st_mutex_unlock(&job->mutex);
	api.g_object_unref(cancel);
	return status;
}
