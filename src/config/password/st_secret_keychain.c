/* SPDX-License-Identifier: BSD-2-Clause */
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <Security/Security.h>

#include "st_hex.h"
#include "st_secret_internal.h"

static CFMutableDictionaryRef
dictionary(void)
{
	return CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks,
	    &kCFTypeDictionaryValueCallBacks);
}

static int
translate(OSStatus status)
{
	switch (status) {
		case errSecSuccess:
			return 0;
		case errSecItemNotFound:
			return IO_ERROR_NOT_FOUND;
		case errSecDuplicateItem:
			return IO_ERROR_ALREADY_EXISTS;
		case errSecUserCanceled:
			return IO_ERROR_CANCELLED;
		case errSecAuthFailed:
		case errSecInteractionNotAllowed:
			return IO_ERROR_PERMISSION_DENIED;
		default:
			return IO_ERROR_IO;
	}
}

static CFStringRef
protocol(const struct st_secret_job *job)
{
	if (!strcmp(job->protocol, "ssh") || !strcmp(job->protocol, "sshna"))
		return kSecAttrProtocolSSH;
	if (!strcmp(job->protocol, "telnets"))
		return kSecAttrProtocolTelnetS;
	return kSecAttrProtocolTelnet;
}

static int
use_item(struct st_secret_job *job, CFDataRef reference, CFDataRef replacement, const char *id, const char *label)
{
	CFMutableDictionaryRef query = dictionary();
	if (!query)
		return IO_ERROR_OUT_OF_MEMORY;
	CFDictionarySetValue(query, kSecValuePersistentRef, reference);
	int status = 0;
	if (replacement) {
		CFMutableDictionaryRef fields = dictionary();
		if (!fields) {
			CFRelease(query);
			return IO_ERROR_OUT_OF_MEMORY;
		}
		CFDictionarySetValue(fields, kSecValueData, replacement);
		status = translate(SecItemUpdate(query, fields));
		CFRelease(fields);
	}
	if (!status) {
		CFTypeRef data = NULL;
		CFDictionarySetValue(query, kSecReturnData, kCFBooleanTrue);
		status = translate(SecItemCopyMatching(query, &data));
		if (!status) {
			status = st_secret_accept(job, (const char *)CFDataGetBytePtr(data),
			    (size_t)CFDataGetLength(data));
			CFRelease(data);
		}
	}
	if (!status && job->action == ST_SECRET_WRITE)
		status = st_secret_add(job, id, label);
	CFRelease(query);
	return status;
}

static int
visit(struct st_secret_job *job, CFDataRef reference, CFDataRef replacement, const char *label, bool create)
{
	char id[4097];
	if (!reference
	    || !st_hex_encode(id, sizeof(id), CFDataGetBytePtr(reference), (size_t)CFDataGetLength(reference)))
		return IO_ERROR_INVALID_FORMAT;
	if (job->action == ST_SECRET_LIST)
		return st_secret_add(job, id, label);
	if (!create && strcmp(job->id, id))
		return IO_ERROR_NOT_FOUND;
	return use_item(job, reference, replacement, id, label);
}

static int
search(struct st_secret_job *job, CFMutableDictionaryRef query, CFDataRef replacement)
{
	CFDictionarySetValue(query, kSecMatchLimit, kSecMatchLimitAll);
	CFDictionarySetValue(query, kSecReturnAttributes, kCFBooleanTrue);
	CFDictionarySetValue(query, kSecReturnPersistentRef, kCFBooleanTrue);
	CFTypeRef results = NULL;
	int       status  = translate(SecItemCopyMatching(query, &results));
	if (status == IO_ERROR_NOT_FOUND && job->action == ST_SECRET_LIST)
		return 0;
	if (status)
		return status;
	if (job->action != ST_SECRET_LIST)
		status = IO_ERROR_NOT_FOUND;
	for (CFIndex i = 0; i < CFArrayGetCount(results); ++i) {
		if (atomic_load(&job->cancelled)) {
			status = IO_ERROR_CANCELLED;
			break;
		}
		CFDictionaryRef item = CFArrayGetValueAtIndex(results, i);
		CFStringRef     path = CFDictionaryGetValue(item, kSecAttrPath);
		if (path && CFStringHasPrefix(path, CFSTR("/syncterm/"))
		    && CFStringHasSuffix(path, CFSTR("/system")) != job->system)
			continue;
		char        name[256] = "", proto[32] = "", label[sizeof(job->entry) + sizeof(job->service) + 4];
		int         port   = 0;
		CFStringRef title  = CFDictionaryGetValue(item, kSecAttrLabel);
		CFStringRef scheme = CFDictionaryGetValue(item, kSecAttrProtocol);
		CFNumberRef number = CFDictionaryGetValue(item, kSecAttrPort);
		if (title)
			CFStringGetCString(title, name, sizeof(name), kCFStringEncodingUTF8);
		if (scheme)
			CFStringGetCString(scheme, proto, sizeof(proto), kCFStringEncodingUTF8);
		if (number)
			CFNumberGetValue(number, kCFNumberIntType, &port);
		if (*job->entry)
			snprintf(label, sizeof(label), "%s (%s)", job->entry, job->service);
		else
			snprintf(label, sizeof(label), "%s %d  %s", proto, port, name);
		status = visit(job, CFDictionaryGetValue(item, kSecValuePersistentRef), replacement, label, false);
		if (job->action == ST_SECRET_LIST ? status != 0 : status != IO_ERROR_NOT_FOUND)
			break;
	}
	CFRelease(results);
	return status;
}

int
st_secret_backend(struct st_secret_job *job)
{
	CFMutableDictionaryRef query  = dictionary();
	bool                   local  = *job->entry != 0;
	CFStringRef server = CFStringCreateWithCString(NULL, local ? job->service : job->host, kCFStringEncodingUTF8);
	CFStringRef user   = CFStringCreateWithCString(NULL, local ? job->entry : job->user, kCFStringEncodingUTF8);
	CFDataRef              data   = NULL;
	int                    status = IO_ERROR_OUT_OF_MEMORY;
	if (!query || !server || !user)
		goto done;
	CFDictionarySetValue(query, kSecClass, local ? kSecClassGenericPassword : kSecClassInternetPassword);
	CFDictionarySetValue(query, local ? kSecAttrService : kSecAttrServer, server);
	CFDictionarySetValue(query, kSecAttrAccount, user);
	if (job->action == ST_SECRET_WRITE) {
		data = CFDataCreate(NULL, (const UInt8 *)job->input, (CFIndex)strlen(job->input));
		if (!data)
			goto done;
	}
	if (atomic_load(&job->cancelled)) {
		status = IO_ERROR_CANCELLED;
	}
	else if (data && !*job->id) {
		if (!local) {
			int         port   = (int)job->port;
			CFNumberRef number = CFNumberCreate(NULL, kCFNumberIntType, &port);
			CFStringRef path   = CFStringCreateWithFormat(NULL, NULL, CFSTR("/syncterm/%s/%s"),
			    job->protocol, job->system ? "system" : "login");
			if (!number || !path) {
				if (number)
					CFRelease(number);
				if (path)
					CFRelease(path);
				goto done;
			}
			CFDictionarySetValue(query, kSecAttrProtocol, protocol(job));
			CFDictionarySetValue(query, kSecAttrPort, number);
			CFDictionarySetValue(query, kSecAttrPath, path);
			CFDictionarySetValue(query, kSecAttrAuthenticationType, kSecAttrAuthenticationTypeDefault);
			CFRelease(number);
			CFRelease(path);
		}
		CFDictionarySetValue(query, kSecValueData, data);
		CFDictionarySetValue(query, kSecReturnPersistentRef, kCFBooleanTrue);
		CFTypeRef reference = NULL;
		status              = translate(SecItemAdd(query, &reference));
		if (!status) {
			status = visit(job, reference, NULL, local ? job->entry : job->host, true);
			CFRelease(reference);
		}
	}
	else {
		status = search(job, query, data);
	}
done:
	if (data)
		CFRelease(data);
	if (user)
		CFRelease(user);
	if (server)
		CFRelease(server);
	if (query)
		CFRelease(query);
	return status;
}

void
st_secret_backend_cancel(struct st_secret_job *job)
{
	(void)job;
}
