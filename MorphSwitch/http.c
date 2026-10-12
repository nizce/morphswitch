/*
 * http.c -- one HTTP POST to the Morph4K input-select endpoint
 *
 * bsdsocket.library is opened and closed around every request, in the
 * task that makes the call (the library is per-task by design). This
 * lets MorphSwitch start before the TCP stack is up, and doesn't keep
 * the library open across a WHDLoad NetShutdown/restart.
 *
 * connect() is done non-blocking with a WaitSelect() timeout: a
 * blocking connect to a Morph4K that is switched off would otherwise
 * stall the commodity for the stack's full TCP connect timeout.
 *
 * Observed device behaviour (from the original field notes): the
 * Morph4K acts on the request and drops the connection at once, so a
 * reset or broken pipe *after* connecting is not treated as failure.
 * If the device does answer, its status line is checked.
 *
 * The device has also been seen to accept a request and not act on it,
 * which no HTTP-level check can catch, so the request is sent
 * cfg->repeat times with a short gap. Only the first send decides the
 * result: by the time the repeats go out the input has almost
 * certainly already changed, so a failure there is not worth
 * reporting as a failed switch.
 */

#include <exec/types.h>
#include <dos/dos.h>

#include <proto/exec.h>
#include <proto/dos.h>

#include <sys/types.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <sys/errno.h>
#include <netinet/in.h>
#include <netdb.h>
#include <proto/bsdsocket.h>

#include <string.h>
#include <stdio.h>

#include "MorphSwitch.h"

/* Defined here, not in main.c: only this file talks to the stack */
struct Library *SocketBase = NULL;

static void SetMsg(char *errbuf, LONG errlen, const char *msg, LONG code)
{
    if (!errbuf || errlen <= 0)
        return;
    if (code)
        snprintf(errbuf, errlen, "%s (errno %ld)", msg, (long)code);
    else
        snprintf(errbuf, errlen, "%s", msg);
    errbuf[errlen - 1] = '\0';
}

/* Name the connect failures that matter here, so a log line says what
   went wrong instead of just a number. */
static const char *ErrName(LONG err)
{
    switch (err)
    {
        case ENETDOWN:      return "network is down";
        case ENETUNREACH:   return "network unreachable";
        case EHOSTDOWN:     return "Morph4K is down";
        case EHOSTUNREACH:  return "no route to Morph4K";
        case ECONNREFUSED:  return "Morph4K refused connection";
        case ETIMEDOUT:     return "Morph4K not answering";
        case EADDRNOTAVAIL: return "no local address";
        case ENOBUFS:       return "no buffer space";
    }
    return "cannot connect to Morph4K";
}

static BOOL Resolve(const char *host, struct in_addr *out)
{
    struct hostent *he;
    in_addr_t       a;

    a = inet_addr((STRPTR)host);
    if (a != INADDR_NONE)
    {
        out->s_addr = a;
        return TRUE;
    }

    he = gethostbyname((STRPTR)host);
    if (!he || he->h_addrtype != AF_INET || he->h_length != sizeof(*out))
        return FALSE;
    memcpy(out, he->h_addr, sizeof(*out));
    return TRUE;
}

/* Non-blocking connect with a timeout. Returns 0 or an errno value. */
static LONG ConnectTimeout(LONG sock, struct sockaddr_in *sa, LONG seconds)
{
    LONG            nb = 1;
    LONG            err;
    socklen_t       errlen = sizeof(err);
    fd_set          wfds;
    struct timeval  tv;

    IoctlSocket(sock, FIONBIO, &nb);

    if (connect(sock, (struct sockaddr *)sa, sizeof(*sa)) < 0)
    {
        err = Errno();
        if (err != EINPROGRESS)
            return err;

        FD_ZERO(&wfds);
        FD_SET(sock, &wfds);
        tv.tv_secs  = seconds;
        tv.tv_micro = 0;

        if (WaitSelect(sock + 1, NULL, &wfds, NULL, &tv, NULL) <= 0)
            return ETIMEDOUT;

        err = 0;
        if (getsockopt(sock, SOL_SOCKET, SO_ERROR, &err, &errlen) < 0)
            return Errno();
        if (err)
            return err;
    }

    nb = 0;
    IoctlSocket(sock, FIONBIO, &nb);
    return 0;
}

/* Send everything; TRUE on success or when the peer closed on us */
static BOOL SendAll(LONG sock, const char *buf, LONG len, LONG *err)
{
    LONG n;

    *err = 0;
    while (len > 0)
    {
        n = send(sock, (APTR)buf, len, 0);
        if (n < 0)
        {
            *err = Errno();
            return (*err == EPIPE || *err == ECONNRESET);
        }
        buf += n;
        len -= n;
    }
    return TRUE;
}

/* Read what the device sends back and pull out the HTTP status code.
   Returns 0 if the connection closed without a status line. */
static LONG ReadStatus(LONG sock)
{
    char reply[256];
    LONG got = 0, n;

    while (got < (LONG)sizeof(reply) - 1)
    {
        n = recv(sock, reply + got, sizeof(reply) - 1 - got, 0);
        if (n <= 0)
            break;
        got += n;
        if (memchr(reply, '\n', got))
            break;
    }
    reply[got] = '\0';

    if (got >= 12 && strncmp(reply, "HTTP/1.", 7) == 0 && reply[8] == ' ')
        return (reply[9] - '0') * 100 + (reply[10] - '0') * 10 + (reply[11] - '0');
    return 0;
}

/* One complete POST. Returns HTTP_OK or an HTTP_#? failure code. */
static LONG SendRequest(const struct MorphConfig *cfg, struct sockaddr_in *sa,
                        const char *request, char *errbuf, LONG errlen)
{
    struct timeval tv;
    LONG           sock, err, status;
    LONG           result = HTTP_OK;

    sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0)
    {
        SetMsg(errbuf, errlen, "Cannot create socket", Errno());
        return HTTP_CONNECT;
    }

    err = ConnectTimeout(sock, sa, cfg->timeout);
    if (err)
    {
        SetMsg(errbuf, errlen, ErrName(err), err);
        result = HTTP_CONNECT;
        goto done;
    }

    tv.tv_secs  = cfg->timeout;
    tv.tv_micro = 0;
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    /* Kept from the original: send() right after connect() failed now
       and then on Roadshow. Never explained; 100 ms costs nothing. */
    Delay(5);

    if (!SendAll(sock, request, strlen(request), &err))
    {
        SetMsg(errbuf, errlen, "Sending request failed", err);
        result = HTTP_SEND;
        goto done;
    }

    status = ReadStatus(sock);
    if (status && (status < 200 || status > 299))
    {
        SetMsg(errbuf, errlen, "Morph4K rejected request, HTTP status", status);
        result = HTTP_STATUS;
    }

done:
    CloseSocket(sock);
    return result;
}

LONG HTTP_SwitchInput(const struct MorphConfig *cfg, LONG input,
                      char *errbuf, LONG errlen)
{
    struct sockaddr_in  sa;
    char                body[64];
    char                request[512];
    LONG                port, type, i;
    LONG                result;

    if (input == INPUT_RTG) { port = cfg->rtgPort;    type = cfg->rtgType;    }
    else                    { port = cfg->nativePort; type = cfg->nativeType; }

    SocketBase = OpenLibrary("bsdsocket.library", 4);
    if (!SocketBase)
    {
        SetMsg(errbuf, errlen, "No TCP/IP stack running", 0);
        return HTTP_NOSTACK;
    }

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port   = htons(MORPH_HTTP_PORT);
    if (!Resolve(cfg->ip, &sa.sin_addr))
    {
        SetMsg(errbuf, errlen, "Cannot resolve Morph4K address", 0);
        result = HTTP_RESOLVE;
        goto done;
    }

    sprintf(body, "{\"port\":%ld,\"type\":%ld}", (long)port, (long)type);
    sprintf(request,
        "POST " MORPH_ENDPOINT " HTTP/1.0\r\n"
        "Host: %s\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: %ld\r\n"
        "X-Requested-With: XMLHttpRequest\r\n"
        "Origin: http://%s\r\n"
        "Connection: close\r\n"
        "\r\n"
        "%s",
        cfg->ip, (long)strlen(body), cfg->ip, body);

    result = SendRequest(cfg, &sa, request, errbuf, errlen);
    if (result != HTTP_OK)
        goto done;

    /* Guard against a request the device accepts but ignores. The
       result of these is deliberately discarded (see the file header). */
    for (i = 1; i < cfg->repeat; i++)
    {
        Delay(REPEAT_TICKS);
        SendRequest(cfg, &sa, request, NULL, 0);
    }

    SetMsg(errbuf, errlen, input == INPUT_RTG ? "Switched to HDMI"
                                              : "Switched to Port A", 0);

done:
    CloseLibrary(SocketBase);
    SocketBase = NULL;
    return result;
}
