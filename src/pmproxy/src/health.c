/*
 * Copyright (c) 2026 Jalal Al-Rashdi.
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License as published
 * by the Free Software Foundation; either version 2.1 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
 * or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public
 * License for more details.
 */
#include "server.h"
#include <dirent.h>

/*
 * Health probes, primarily for container orchestration systems.
 *
 * liveness  - the event loop is able to answer requests, nothing more; a
 *             failure here means a restart is needed, so problems beyond
 *             pmproxy (which a restart will not fix) are not considered.
 * readiness - liveness, and pmcd is accepting client connections.
 * startup   - readiness, and no automated PMDA installation is in progress.
 */
typedef enum pmHealthRestKey {
    RESTKEY_STARTUP	= 1,
    RESTKEY_LIVENESS,
    RESTKEY_READINESS,
} pmHealthRestKey;

typedef struct pmHealthRestCommand {
    const char		*url;
    pmHealthRestKey	key;
} pmHealthRestCommand;

/* a client waiting for the outcome of a check */
typedef struct pmHealthWaiter {
    struct pmHealthWaiter	*next;
    struct client	*client;
    pmHealthRestKey	restkey;
} pmHealthWaiter;

typedef struct pmHealthBaton {
    uv_work_t		work;
    sds			host;		/* pmcd to be checked */
    int			connected;	/* pmcd is accepting connections */
    int			installing;	/* PMDA installation in progress */
    pmHealthWaiter	*waiters;	/* accessed from event loop only */
} pmHealthBaton;

static const pmHealthRestCommand commands[] = {
    { .key = RESTKEY_STARTUP, .url = "/health/startup" },
    { .key = RESTKEY_LIVENESS, .url = "/health/liveness" },
    { .key = RESTKEY_READINESS, .url = "/health/readiness" },
    { .url = NULL }	/* sentinel */
};

static sds pmhealth_pmcd_host;	/* pmcd to be checked, NULL if none */
static pmHealthBaton *pmhealth_active;	/* check in progress, else NULL */

/* Markers from the pmcd startup script - see _pmda_enact in rc_pmcd */
static const char * const install_markers[] = {
    ".NeedInstall",		/* automated Install is yet to start */
    ".NeedInstall.pending",	/* automated Install is running now */
};

static void
pmhealth_reply(struct client *client, http_code_t code, const char *failure)
{
    sds			msg;

    if (client->u.http.flags & HTTP_FLAG_NO_BODY)
	msg = NULL;		/* HTTP HEAD, OPTIONS or TRACE */
    else if (failure)
	msg = sdscatfmt(sdsempty(),
			"{\"message\":\"%s\",\"success\":false}\r\n", failure);
    else
	msg = sdsnew("{\"success\":true}\r\n");
    http_reply(client, msg, code, HTTP_FLAG_JSON, HTTP_OPTIONS_GET);
}

/*
 * The PMDA installation markers are local files, so these are only of
 * interest when it is the local pmcd that is being checked.
 */
static int
pmhealth_local_pmcd(const char *host)
{
    __pmHashCtl		attrs;
    __pmHostSpec	*hosts = NULL;
    __pmSockAddr	*addr = NULL;
    char		*msg = NULL;
    int			sts, count = 0;

    __pmHashInit(&attrs);
    if ((sts = __pmParseHostAttrsSpec(host,
				&hosts, &count, &attrs, &msg)) < 0) {
	free(msg);
	return 0;
    }
    if (count < 1)
	sts = 0;
    else if (hosts[0].nports < 0)	/* local: or unix: domain socket */
	sts = 1;
    else if ((addr = __pmStringToSockAddr(hosts[0].name)) != NULL &&
	     __pmSockAddrIsLoopBack(addr))	/* 127.0.0.1 or ::1 */
	sts = 1;
    else
	sts = (__pmIsLocalhost(hosts[0].name) == 1);
    if (addr)
	__pmSockAddrFree(addr);
    __pmFreeHostAttrsSpec(hosts, count, &attrs);
    __pmHashClear(&attrs);
    return sts;
}

static int
pmhealth_install_pending(void)
{
    struct dirent	*dp;
    const char		*pmdas = pmGetConfig("PCP_PMDAS_DIR");
    char		path[MAXPATHLEN];
    int			i, sep = pmPathSeparator(), pending = 0;
    DIR			*dirp;

    if ((dirp = opendir(pmdas)) == NULL)
	return 0;
    while (!pending && (dp = readdir(dirp)) != NULL) {
	if (dp->d_name[0] == '.')
	    continue;
	for (i = 0; i < sizeof(install_markers) / sizeof(char *); i++) {
	    pmsprintf(path, sizeof(path), "%s%c%s%c%s",
			pmdas, sep, dp->d_name, sep, install_markers[i]);
	    if (access(path, F_OK) != 0)
		continue;
	    if (pmDebugOptions.http)
		fprintf(stderr, "%s: found %s\n", "pmhealth_install_pending", path);
	    pending = 1;
	    break;
	}
    }
    closedir(dirp);
    return pending;
}

static int
pmhealth_connect_pmcd(const char *host)
{
    int			ctx, saved;

    saved = pmWhichContext();		/* preserve any caller context */
    if ((ctx = pmNewContext(PM_CONTEXT_HOST, host)) >= 0)
	pmDestroyContext(ctx);
    else if (pmDebugOptions.http)
	fprintf(stderr, "%s: %s: %s\n", "pmhealth_connect_pmcd",
			host, pmErrStr(ctx));
    if (saved >= 0)
	pmUseContext(saved);
    return ctx;
}

/* runs in a libuv worker thread, as connecting to pmcd may block */
static void
pmhealth_check(uv_work_t *work)
{
    pmHealthBaton	*baton = (pmHealthBaton *)work->data;

    if (pmhealth_connect_pmcd(baton->host) < 0)
	return;
    baton->connected = 1;
    baton->installing = pmhealth_local_pmcd(baton->host) &&
			pmhealth_install_pending();
}

/* runs in the main event loop, after pmhealth_check has completed */
static void
pmhealth_check_done(uv_work_t *work, int status)
{
    pmHealthBaton	*baton = (pmHealthBaton *)work->data;
    pmHealthWaiter	*waiter;
    struct client	*client;
    const char		*failure;

    pmhealth_active = NULL;
    while ((waiter = baton->waiters) != NULL) {
	baton->waiters = waiter->next;
	client = waiter->client;

	if (!baton->connected)
	    failure = "pmcd is not accepting connections";
	else if (baton->installing && waiter->restkey == RESTKEY_STARTUP)
	    failure = "PMDA installation is in progress";
	else
	    failure = NULL;

	/* the client may have given up waiting and disconnected */
	if (status == 0 && !client_is_closed(client))
	    pmhealth_reply(client, failure ?
			HTTP_STATUS_SERVICE_UNAVAILABLE : HTTP_STATUS_OK,
			failure);
	free(waiter);

	/* release lock of pmhealth_request_done */
	client_put(client);
    }
    sdsfree(baton->host);
    free(baton);
}

static int
pmhealth_request_url(struct client *client, sds url, dict *parameters)
{
    const pmHealthRestCommand	*cp;

    (void)parameters;
    for (cp = &commands[0]; cp->url; cp++) {
	if (strcmp(url, cp->url) == 0) {
	    client->u.http.data = (void *)cp;
	    return 1;
	}
    }
    return 0;
}

static int
pmhealth_request_done(struct client *client)
{
    const pmHealthRestCommand	*command = client->u.http.data;
    pmHealthBaton		*baton = pmhealth_active;
    pmHealthWaiter		*waiter;

    if (client->u.http.parser.status_code) {
	pmhealth_reply(client, client->u.http.parser.status_code,
			"request refused");
	return 1;
    }

    switch (client->u.http.parser.method) {
    case HTTP_GET:
    case HTTP_HEAD:	/* same status code as GET would give */
	break;
    case HTTP_OPTIONS:
    case HTTP_TRACE:
	pmhealth_reply(client, HTTP_STATUS_OK, NULL);
	return 0;
    default:
	pmhealth_reply(client, HTTP_STATUS_METHOD_NOT_ALLOWED,
			"method not allowed");
	return 0;
    }

    if (command->key == RESTKEY_LIVENESS || pmhealth_pmcd_host == NULL) {
	pmhealth_reply(client, HTTP_STATUS_OK, NULL);
	return 0;
    }

    if ((waiter = calloc(1, sizeof(*waiter))) == NULL ||
	(baton == NULL && (baton = calloc(1, sizeof(*baton))) == NULL)) {
	free(waiter);
	pmhealth_reply(client, HTTP_STATUS_INTERNAL_SERVER_ERROR,
			"out of memory");
	return 0;
    }

    /* reference to prevent freeing while waiting for the worker thread */
    client_get(client);
    waiter->client = client;
    waiter->restkey = command->key;
    waiter->next = baton->waiters;
    baton->waiters = waiter;

    /*
     * Requests arriving during a check share its outcome, so that probes
     * never use more than one of the worker threads (these are shared with
     * the other servlets, and are held for some time if pmcd is hung).
     */
    if (pmhealth_active == NULL) {
	pmhealth_active = baton;
	baton->work.data = baton;
	baton->host = sdsdup(pmhealth_pmcd_host);
	uv_queue_work(client->proxy->events, &baton->work,
			pmhealth_check, pmhealth_check_done);
    }
    return 0;
}

static void
pmhealth_servlet_setup(struct proxy *proxy)
{
    sds			option;

    option = pmIniFileLookup(proxy->config, "health", "pmcd_host");
    if (option == NULL)
	pmhealth_pmcd_host = sdsnew("localhost");
    else if (sdslen(option) > 0)
	pmhealth_pmcd_host = sdsdup(option);
    else	/* explicitly empty, pmproxy is deployed without a pmcd */
	pmhealth_pmcd_host = NULL;
}

static void
pmhealth_servlet_close(struct proxy *proxy)
{
    (void)proxy;
    sdsfree(pmhealth_pmcd_host);
    pmhealth_pmcd_host = NULL;
}

struct servlet pmhealth_servlet = {
    .name		= "health",
    .setup 		= pmhealth_servlet_setup,
    .close 		= pmhealth_servlet_close,
    .on_url		= pmhealth_request_url,
    .on_done		= pmhealth_request_done,
};
