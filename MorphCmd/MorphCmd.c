/*
 * MorphCmd -- set the Morph4K input from a script
 *
 *   MorphCmd HDMI|VGA [IP <addr>] [RETRIES <n>] [DELAY <secs>] [VERBOSE]
 *
 * Meant for S:WHDLoad-Startup ("MorphCmd VGA" before NetShutdown) and
 * S:WHDLoad-Cleanup ("MorphCmd HDMI" after the stack is restarted).
 * The stack may not be back yet when Cleanup runs, so RETRIES/DELAY
 * let MorphCmd wait for it instead of the script guessing a "Wait N":
 *
 *   MorphCmd HDMI RETRIES 10 DELAY 1
 *
 * tries once a second for up to ten seconds and stops at the first
 * success. Network failures always give RC 0 so WHDLoad never shows a
 * requester for them; only bad arguments return an error.
 *
 * IP, port/type and REPEAT default to the ones in ENV:/ENVARC:
 * MorphSwitch.prefs when that file exists, so the two programs cannot
 * drift apart. Each switch is sent REPEAT times (default 2) because the
 * device has been seen to accept a request and not act on it. This file is self-contained on purpose: it is built on
 * its own and must not depend on the MorphSwitch sources.
 *
 * Build: m68k-amigaos-gcc -O2 -m68030 -msoft-float -noixemul
 *        -o MorphCmd MorphCmd.c -lamiga
 */

#include <exec/types.h>
#include <dos/dos.h>
#include <dos/rdargs.h>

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
#include <stdlib.h>

static const char verstr[] __attribute__((used)) = "$VER: MorphCmd 2.2 (1.1.2027)";

/* Same defaults as MorphSwitch.h; overridden by MorphSwitch.prefs */
#define DEF_IP          "192.168.2.6"
#define DEF_NATIVE_PORT 1
#define DEF_NATIVE_TYPE 16
#define DEF_RTG_PORT    3
#define DEF_RTG_TYPE    48
#define DEF_TIMEOUT     5
#define DEF_REPEAT      2       /* see MorphSwitch.h */
#define MAX_REPEAT      5
#define REPEAT_TICKS    10      /* 200 ms between the sends */

#define MORPH_HTTP_PORT 80
#define MORPH_ENDPOINT  "/morph/input_select/set"
#define HOLD_FILE       "ENV:MorphSwitch.hold"     /* see MorphSwitch.h */

#define TEMPLATE        "INPUT/A,IP/K,RETRIES/N/K,DELAY/N/K,VERBOSE/S"
enum { ARG_INPUT, ARG_IP, ARG_RETRIES, ARG_DELAY, ARG_VERBOSE, ARG_COUNT };

struct Library *SocketBase = NULL;

struct Settings
{
    char ip[64];
    LONG nativePort, nativeType, rtgPort, rtgType, timeout, repeat;
};

/* ------------------------------------------------------------------ */
/* Prefs (subset of MorphSwitch's config.c)                            */

static char *Trim(char *s)
{
    char *end;

    while (*s == ' ' || *s == '\t')
        s++;
    end = s + strlen(s);
    while (end > s && (end[-1] == ' ' || end[-1] == '\t' ||
                       end[-1] == '\n' || end[-1] == '\r'))
        *--end = '\0';
    return s;
}

static BOOL LoadPrefs(struct Settings *st, const char *path)
{
    BPTR  fh;
    char  line[128];
    char *key, *val;

    fh = Open((STRPTR)path, MODE_OLDFILE);
    if (!fh)
        return FALSE;

    while (FGets(fh, line, sizeof(line)))
    {
        key = Trim(line);
        if (*key == '\0' || *key == ';' || *key == '#')
            continue;
        val = strchr(key, '=');
        if (!val)
            continue;
        *val++ = '\0';
        key = Trim(key);
        val = Trim(val);

        if (!stricmp(key, "IP"))
        {
            strncpy(st->ip, val, sizeof(st->ip) - 1);
            st->ip[sizeof(st->ip) - 1] = '\0';
        }
        else if (!stricmp(key, "NATIVE_PORT")) st->nativePort = atoi(val);
        else if (!stricmp(key, "NATIVE_TYPE")) st->nativeType = atoi(val);
        else if (!stricmp(key, "RTG_PORT"))    st->rtgPort    = atoi(val);
        else if (!stricmp(key, "RTG_TYPE"))    st->rtgType    = atoi(val);
        else if (!stricmp(key, "TIMEOUT"))     st->timeout    = atoi(val);
        else if (!stricmp(key, "REPEAT"))      st->repeat     = atoi(val);
    }
    Close(fh);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* HTTP (same logic as MorphSwitch's http.c)                           */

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

static char s_reason[80];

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

static LONG ConnectTimeout(LONG sock, struct sockaddr_in *sa, LONG seconds)
{
    LONG            nb = 1, err;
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

/* One complete POST. Returns NULL on success, else a short reason. */
static const char *OneRequest(const struct Settings *st, struct sockaddr_in *sa,
                              const char *request)
{
    struct timeval  tv;
    char            reply[64];
    const char     *result = NULL;
    LONG            sock, err, n, len;
    const char     *p;

    sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0)
        return "cannot create socket";

    err = ConnectTimeout(sock, sa, st->timeout);
    if (err)
    {
        sprintf(s_reason, "%s (errno %ld)", ErrName(err), (long)err);
        result = s_reason;
        goto done;
    }

    tv.tv_secs  = st->timeout;
    tv.tv_micro = 0;
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    Delay(5);   /* see MorphSwitch http.c: kept from field testing */

    p   = request;
    len = strlen(request);
    while (len > 0)
    {
        n = send(sock, (APTR)p, len, 0);
        if (n < 0)
        {
            err = Errno();
            /* The device drops the connection as soon as it has acted */
            if (err == EPIPE || err == ECONNRESET)
                break;
            sprintf(s_reason, "send failed (errno %ld)", (long)err);
            result = s_reason;
            goto done;
        }
        p   += n;
        len -= n;
    }

    /* If the device does answer, take a non-2xx status as failure */
    n = recv(sock, reply, sizeof(reply) - 1, 0);
    if (n >= 12 && strncmp(reply, "HTTP/1.", 7) == 0 && reply[8] == ' ' &&
        reply[9] != '2')
        result = "Morph4K rejected the request";

done:
    CloseSocket(sock);
    return result;
}

/* Returns NULL on success, otherwise a short reason */
static const char *SwitchInput(const struct Settings *st, BOOL toRTG)
{
    struct sockaddr_in  sa;
    char                body[64], request[512];
    const char         *result;
    LONG                port, type, i;

    if (toRTG) { port = st->rtgPort;    type = st->rtgType;    }
    else       { port = st->nativePort; type = st->nativeType; }

    SocketBase = OpenLibrary("bsdsocket.library", 4);
    if (!SocketBase)
        return "no TCP/IP stack";

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port   = htons(MORPH_HTTP_PORT);
    if (!Resolve(st->ip, &sa.sin_addr))
    {
        result = "cannot resolve address";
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
        st->ip, (long)strlen(body), st->ip, body);

    result = OneRequest(st, &sa, request);
    if (result)
        goto done;

    /* The Morph4K sometimes accepts a request without acting on it, and
       nothing in the reply says so. Send it again; switching to the
       input it is already on is harmless. Failures here are ignored --
       the first request almost certainly did the job. */
    for (i = 1; i < st->repeat; i++)
    {
        Delay(REPEAT_TICKS);
        OneRequest(st, &sa, request);
    }

done:
    CloseLibrary(SocketBase);
    SocketBase = NULL;
    return result;
}

/* ------------------------------------------------------------------ */

int main(void)
{
    struct RDArgs  *rda;
    LONG            args[ARG_COUNT];
    struct Settings st;
    const char     *input, *why = NULL;
    BOOL            toRTG, verbose;
    LONG            retries = 1, delay = 2, attempt;

    memset(args, 0, sizeof(args));
    rda = ReadArgs((CONST_STRPTR)TEMPLATE, args, NULL);
    if (!rda)
    {
        PrintFault(IoErr(), (CONST_STRPTR)"MorphCmd");
        Printf((CONST_STRPTR)"Usage: MorphCmd " TEMPLATE "\n");
        return RETURN_ERROR;
    }

    input = (const char *)args[ARG_INPUT];
    if (!stricmp(input, "HDMI") || !stricmp(input, "RTG"))
        toRTG = TRUE;
    else if (!stricmp(input, "VGA") || !stricmp(input, "NATIVE") ||
             !stricmp(input, "RGB") || !stricmp(input, "PORTA"))
        toRTG = FALSE;
    else
    {
        Printf((CONST_STRPTR)"MorphCmd: INPUT must be HDMI or VGA\n");
        FreeArgs(rda);
        return RETURN_ERROR;
    }

    memset(&st, 0, sizeof(st));
    strcpy(st.ip, DEF_IP);
    st.nativePort = DEF_NATIVE_PORT;
    st.nativeType = DEF_NATIVE_TYPE;
    st.rtgPort    = DEF_RTG_PORT;
    st.rtgType    = DEF_RTG_TYPE;
    st.timeout    = DEF_TIMEOUT;
    st.repeat     = DEF_REPEAT;
    if (!LoadPrefs(&st, "ENV:MorphSwitch.prefs"))
        LoadPrefs(&st, "ENVARC:MorphSwitch.prefs");
    if (st.timeout < 1 || st.timeout > 60)
        st.timeout = DEF_TIMEOUT;
    if (st.repeat < 1 || st.repeat > MAX_REPEAT)
        st.repeat = DEF_REPEAT;

    if (args[ARG_IP])
    {
        strncpy(st.ip, (const char *)args[ARG_IP], sizeof(st.ip) - 1);
        st.ip[sizeof(st.ip) - 1] = '\0';
    }
    if (args[ARG_RETRIES]) retries = *(LONG *)args[ARG_RETRIES];
    if (args[ARG_DELAY])   delay   = *(LONG *)args[ARG_DELAY];
    verbose = args[ARG_VERBOSE] != 0;
    FreeArgs(rda);

    if (retries < 1) retries = 1;
    if (delay < 0)   delay   = 0;

    /* Tell a running MorphSwitch to keep its hands off for a while
       (HOLD_FILE in MorphSwitch.h): before the request, so that its
       periodic re-assert cannot undo a switch to the native input in
       the seconds before WHDLoad stops the OS. HDMI ends the hold. */
    if (toRTG)
        DeleteFile((CONST_STRPTR)HOLD_FILE);
    else
    {
        BPTR fh = Open((CONST_STRPTR)HOLD_FILE, MODE_NEWFILE);
        if (fh)
        {
            Write(fh, (APTR)"1\n", 2);
            Close(fh);
        }
    }

    for (attempt = 1; attempt <= retries; attempt++)
    {
        why = SwitchInput(&st, toRTG);
        if (!why)
            break;
        if (verbose)
            Printf((CONST_STRPTR)"MorphCmd: attempt %ld of %ld failed: %s\n",
                   attempt, retries, (ULONG)why);
        if (attempt < retries && delay > 0)
        {
            /* CTRL-C aborts the wait so a stuck script can be stopped */
            if (SetSignal(0, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C)
                break;
            Delay(delay * TICKS_PER_SECOND);
        }
    }

    if (verbose)
    {
        if (why)
            Printf((CONST_STRPTR)"MorphCmd: giving up (%s)\n", (ULONG)why);
        else
            Printf((CONST_STRPTR)"MorphCmd: Morph4K set to %s\n",
                   (ULONG)(toRTG ? "HDMI" : "Port A"));
    }

    /* Fire and forget: network trouble must not stop a WHDLoad script */
    return RETURN_OK;
}
