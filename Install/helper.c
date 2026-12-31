/*
 * helper.c -- InstallHelper: what the Install-MorphSwitch script cannot
 *             do in the Installer language
 *
 *   InstallHelper <CMD> [PATH <file>] [IP <addr>] [DIR <drawer>]
 *
 *   USERSTARTUP PATH <program>  put  Run >NIL: "<program>"  into
 *                               <DIR>User-Startup, in a marked block
 *   NOUSERSTARTUP               take that block out of User-Startup
 *   WHDLOAD                     put the MorphCmd lines into
 *                               <DIR>WHDLoad-Startup and -Cleanup
 *   WHDCHECK                    RC = 1 if -Startup would get a line,
 *                               + 2 if -Cleanup would (0: nothing to do)
 *   REMOVE                      take all the marked blocks out again
 *   OLDLINE                     RC 0 if User-Startup starts MorphSwitch
 *                               from a line outside the block, else 5
 *   COMMENTOLD                  comment such lines out
 *   STOP                        send Ctrl-C to a running MorphSwitch and
 *                               wait for it to end. RC 0 stopped, 5 none
 *   GETIP                       copy IP from the prefs file to the
 *                               variable ENV:MorphSwitchIP
 *   SETIP IP <addr>             write the prefs file with that address,
 *                               every other value kept (defaults when
 *                               there is no file yet)
 *
 * DIR defaults to "S:" and exists so the edits can be tried on copies.
 *
 * A block looks like the ones Installer's own (startup) makes:
 *
 *   ;BEGIN MorphSwitch
 *   Run >NIL: "SYS:WBStartup/MorphSwitch"
 *   ;END MorphSwitch
 *
 * Before a file is changed for the first time it is copied to
 * <file>.pre-MorphSwitch; that copy is never overwritten or deleted.
 * A WHDLoad script that already calls MorphCmd outside a block is left
 * alone: someone has set it up by hand.
 *
 * Build: m68k-amigaos-gcc -O2 -m68030 -msoft-float -noixemul
 *        -I../MorphSwitch -o InstallHelper helper.c
 *        ../MorphSwitch/config.c -lamiga
 */

#include <exec/types.h>
#include <exec/memory.h>
#include <exec/execbase.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <dos/rdargs.h>
#include <dos/var.h>

#include <proto/exec.h>
#include <proto/dos.h>

#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "MorphSwitch.h"

static const char verstr[] __attribute__((used)) =
    "$VER: InstallHelper " MS_VERSTRING " (" MS_DATE ")";

#define TEMPLATE    "CMD/A,PATH/K,IP/K,DIR/K"
enum { ARG_CMD, ARG_PATH, ARG_IP, ARG_DIR, ARG_COUNT };

#define BLOCK_BEGIN  ";BEGIN MorphSwitch"
#define BLOCK_END    ";END MorphSwitch"
#define BACKUP_EXT  ".pre-MorphSwitch"

#define WHD_STARTUP_LINE    "C:MorphCmd VGA"
#define WHD_CLEANUP_LINE    "C:MorphCmd HDMI RETRIES 15 DELAY 1"

/* ------------------------------------------------------------------ */
/* A text file in memory, as an array of lines                         */

#define MAX_LINES   2000
#define MAX_PATH    256

struct Text
{
    char   *buf;                /* the file, lines NUL-terminated in place */
    char   *line[MAX_LINES];
    LONG    count;
    BOOL    exists;
};

static BOOL Text_Load(struct Text *t, const char *path)
{
    BPTR  fh;
    LONG  size, i;
    char *p;

    memset(t, 0, sizeof(*t));

    fh = Open((STRPTR)path, MODE_OLDFILE);
    if (!fh)
        return IoErr() == ERROR_OBJECT_NOT_FOUND;   /* missing is fine */

    t->exists = TRUE;
    Seek(fh, 0, OFFSET_END);
    size = Seek(fh, 0, OFFSET_BEGINNING);
    t->buf = AllocVec(size + 2, MEMF_ANY);
    if (!t->buf || Read(fh, t->buf, size) != size)
    {
        Close(fh);
        return FALSE;
    }
    Close(fh);
    t->buf[size] = '\0';

    p = t->buf;
    while (*p && t->count < MAX_LINES)
    {
        t->line[t->count++] = p;
        while (*p && *p != '\n')
            p++;
        if (*p == '\n')
            *p++ = '\0';
    }
    /* A file with more lines than this is not one of ours to edit */
    if (*p)
        return FALSE;

    /* Tolerate CR LF files */
    for (i = 0; i < t->count; i++)
    {
        size = strlen(t->line[i]);
        if (size > 0 && t->line[i][size - 1] == '\r')
            t->line[i][size - 1] = '\0';
    }
    return TRUE;
}

static void Text_Free(struct Text *t)
{
    if (t->buf)
        FreeVec(t->buf);
    t->buf = NULL;
}

static BOOL Text_Save(const struct Text *t, const char *path)
{
    BPTR fh;
    LONG i, len;
    BOOL ok = TRUE;

    fh = Open((STRPTR)path, MODE_NEWFILE);
    if (!fh)
        return FALSE;
    for (i = 0; i < t->count && ok; i++)
    {
        len = strlen(t->line[i]);
        ok = Write(fh, t->line[i], len) == len && Write(fh, "\n", 1) == 1;
    }
    Close(fh);
    return ok;
}

static BOOL Text_Insert(struct Text *t, LONG at, const char *s)
{
    LONG i;

    if (t->count >= MAX_LINES)
        return FALSE;
    for (i = t->count; i > at; i--)
        t->line[i] = t->line[i - 1];
    t->line[at] = (char *)s;
    t->count++;
    return TRUE;
}

static void Text_Delete(struct Text *t, LONG at)
{
    LONG i;

    for (i = at; i < t->count - 1; i++)
        t->line[i] = t->line[i + 1];
    t->count--;
}

static const char *SkipBlanks(const char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    return s;
}

/* Case-insensitive strstr */
static BOOL Contains(const char *hay, const char *needle)
{
    LONG n = strlen(needle);

    for (; *hay; hay++)
        if (strnicmp(hay, needle, n) == 0)
            return TRUE;
    return FALSE;
}

/* Index of the block's ;BEGIN line and its ;END line, or FALSE */
static BOOL FindBlock(const struct Text *t, LONG *first, LONG *last)
{
    LONG i, j;

    for (i = 0; i < t->count; i++)
    {
        if (stricmp(SkipBlanks(t->line[i]), BLOCK_BEGIN) == 0)
        {
            for (j = i + 1; j < t->count; j++)
            {
                if (stricmp(SkipBlanks(t->line[j]), BLOCK_END) == 0)
                {
                    *first = i;
                    *last  = j;
                    return TRUE;
                }
            }
        }
    }
    return FALSE;
}

static BOOL RemoveBlock(struct Text *t)
{
    LONG first, last, i;
    BOOL any = FALSE;

    while (FindBlock(t, &first, &last))
    {
        for (i = first; i <= last; i++)
            Text_Delete(t, first);
        any = TRUE;
    }
    return any;
}

/* A line outside the block that is not a comment and mentions `word` */
static LONG FindForeign(const struct Text *t, const char *word, LONG from)
{
    LONG        first = -1, last = -1, i;
    const char *s;

    FindBlock(t, &first, &last);
    for (i = from; i < t->count; i++)
    {
        if (i >= first && i <= last)
            continue;
        s = SkipBlanks(t->line[i]);
        if (*s == ';' || *s == '\0')
            continue;
        if (Contains(s, word))
            return i;
    }
    return -1;
}

/* Keep the file as it was before we first touched it */
static BOOL Backup(const char *path)
{
    char  name[MAX_PATH + 20];
    char  buf[1024];
    BPTR  in, out, lock;
    LONG  n;
    BOOL  ok = TRUE;

    snprintf(name, sizeof(name), "%s" BACKUP_EXT, path);
    lock = Lock((STRPTR)name, ACCESS_READ);
    if (lock)
    {
        UnLock(lock);
        return TRUE;
    }

    in = Open((STRPTR)path, MODE_OLDFILE);
    if (!in)
        return TRUE;            /* nothing to back up */
    out = Open((STRPTR)name, MODE_NEWFILE);
    if (!out)
    {
        Close(in);
        return FALSE;
    }
    while ((n = Read(in, buf, sizeof(buf))) > 0)
    {
        if (Write(out, buf, n) != n)
        {
            ok = FALSE;
            break;
        }
    }
    if (n < 0)
        ok = FALSE;
    Close(out);
    Close(in);
    return ok;
}

/* Protection bits of a file, or -1 if it does not exist. Rewriting a
   file gives it the default bits, which would take the "s" (script)
   bit off a WHDLoad script. */
static LONG GetProtection(const char *path)
{
    struct FileInfoBlock *fib;
    BPTR                  lock;
    LONG                  bits = -1;

    lock = Lock((STRPTR)path, ACCESS_READ);
    if (!lock)
        return -1;
    fib = AllocDosObject(DOS_FIB, NULL);
    if (fib)
    {
        if (Examine(lock, fib))
            bits = fib->fib_Protection;
        FreeDosObject(DOS_FIB, fib);
    }
    UnLock(lock);
    return bits;
}

static BOOL Commit(const struct Text *t, const char *path)
{
    LONG bits = GetProtection(path);

    if (!Backup(path))
    {
        Printf((STRPTR)"InstallHelper: cannot write a backup of %s\n", (ULONG)path);
        return FALSE;
    }
    if (!Text_Save(t, path))
    {
        Printf((STRPTR)"InstallHelper: cannot write %s\n", (ULONG)path);
        return FALSE;
    }
    if (bits != -1)
        SetProtection((STRPTR)path, bits & ~FIBF_ARCHIVE);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Commands that edit scripts                                          */

/* Replace the block in `path` by one with `body`. `top` puts a new
   block after the leading ".key"-style lines instead of at the end. */
static LONG SetBlock(const char *path, const char *body, BOOL top, BOOL create)
{
    struct Text t;
    LONG        at, rc = RETURN_FAIL;

    if (!Text_Load(&t, path))
    {
        Printf((STRPTR)"InstallHelper: cannot read %s\n", (ULONG)path);
        goto done;
    }
    if (!t.exists && !create)
    {
        rc = RETURN_WARN;
        goto done;
    }

    RemoveBlock(&t);

    at = t.count;
    if (top)
        for (at = 0; at < t.count && t.line[at][0] == '.'; at++)
            ;

    if (!Text_Insert(&t, at, BLOCK_BEGIN) ||
        !Text_Insert(&t, at + 1, body) ||
        !Text_Insert(&t, at + 2, BLOCK_END))
        goto done;

    if (Commit(&t, path))
        rc = RETURN_OK;

done:
    Text_Free(&t);
    return rc;
}

static LONG DropBlock(const char *path)
{
    struct Text t;
    LONG        rc = RETURN_OK;

    if (!Text_Load(&t, path))
        rc = RETURN_FAIL;
    else if (t.exists && RemoveBlock(&t) && !Commit(&t, path))
        rc = RETURN_FAIL;
    Text_Free(&t);
    return rc;
}

/* TRUE if the WHDLoad script exists and has no MorphCmd line of its
   own, i.e. it is one we would add our block to */
static BOOL WantsWHDBlock(const char *path)
{
    struct Text t;
    BOOL        wants;

    wants = Text_Load(&t, path) && t.exists && FindForeign(&t, "MorphCmd", 0) < 0;
    Text_Free(&t);
    return wants;
}

static LONG CommentOld(const char *path, BOOL change)
{
    struct Text  t;
    static char  repl[8][MAX_PATH + 80];
    LONG         i = 0, n = 0, rc = RETURN_WARN;

    if (!Text_Load(&t, path))
    {
        Text_Free(&t);
        return RETURN_FAIL;
    }

    while ((i = FindForeign(&t, "MorphSwitch", i)) >= 0 && n < 8)
    {
        snprintf(repl[n], sizeof(repl[n]), ";%s ; replaced by the MorphSwitch installer",
                 t.line[i]);
        t.line[i] = repl[n];
        n++;
        i++;
    }

    if (n > 0)
        rc = change ? (Commit(&t, path) ? RETURN_OK : RETURN_FAIL) : RETURN_OK;

    Text_Free(&t);
    return rc;
}

/* ------------------------------------------------------------------ */
/* STOP                                                                */

/* Is this the MorphSwitch commodity? Its name is "MorphSwitch" when
   started from Workbench; from a Shell or `Run` the task is a CLI
   process and the name is in its CommandLineInterface. */
static BOOL IsMorphSwitch(struct Task *task)
{
    struct Process              *proc;
    struct CommandLineInterface *cli;
    UBYTE                       *bstr;
    char                         name[MAX_PATH];
    LONG                         len;

    if (task->tc_Node.ln_Type != NT_PROCESS)
        return FALSE;
    proc = (struct Process *)task;

    if (proc->pr_CLI)
    {
        cli  = (struct CommandLineInterface *)BADDR(proc->pr_CLI);
        bstr = (UBYTE *)BADDR(cli->cli_CommandName);
        if (!bstr)
            return FALSE;
        len = bstr[0];
        if (len >= MAX_PATH)
            len = MAX_PATH - 1;
        memcpy(name, bstr + 1, len);
        name[len] = '\0';
        return stricmp((char *)FilePart((STRPTR)name), "MorphSwitch") == 0;
    }

    return task->tc_Node.ln_Name &&
           stricmp((char *)FilePart((STRPTR)task->tc_Node.ln_Name), "MorphSwitch") == 0;
}

/* Signal every MorphSwitch with Ctrl-C; returns how many there were */
static LONG SignalMorphSwitch(BOOL signal)
{
    struct ExecBase *eb = SysBase;
    struct Node     *n;
    LONG             found = 0;

    Forbid();
    for (n = eb->TaskWait.lh_Head; n->ln_Succ; n = n->ln_Succ)
    {
        if (IsMorphSwitch((struct Task *)n))
        {
            found++;
            if (signal)
                Signal((struct Task *)n, SIGBREAKF_CTRL_C);
        }
    }
    for (n = eb->TaskReady.lh_Head; n->ln_Succ; n = n->ln_Succ)
    {
        if (IsMorphSwitch((struct Task *)n))
        {
            found++;
            if (signal)
                Signal((struct Task *)n, SIGBREAKF_CTRL_C);
        }
    }
    Permit();
    return found;
}

static LONG StopMorphSwitch(void)
{
    LONG i;

    if (SignalMorphSwitch(TRUE) == 0)
        return RETURN_WARN;

    /* It may be in the middle of a request to a Morph4K that is not
       answering (TIMEOUT, 5 s by default, per step), so be patient,
       but not for ever: the installer is waiting for us. */
    for (i = 0; i < 30 * 5; i++)
    {
        Delay(10);
        if (SignalMorphSwitch(FALSE) == 0)
            return RETURN_OK;
        if (CheckSignal(SIGBREAKF_CTRL_C))
            break;
    }
    return RETURN_ERROR;
}

/* ------------------------------------------------------------------ */

static void MakePath(char *out, const char *dir, const char *name)
{
    snprintf(out, MAX_PATH, "%s", dir);
    AddPart((STRPTR)out, (STRPTR)name, MAX_PATH);
}

int main(void)
{
    static struct MorphConfig cfg;
    struct RDArgs *rda;
    LONG           args[ARG_COUNT];
    char           user[MAX_PATH], whdStart[MAX_PATH], whdClean[MAX_PATH];
    static char    body[MAX_PATH + 32];
    const char    *cmd, *dir;
    LONG           rc = RETURN_ERROR;

    memset(args, 0, sizeof(args));
    rda = ReadArgs((STRPTR)TEMPLATE, args, NULL);
    if (!rda)
    {
        PrintFault(IoErr(), (STRPTR)"InstallHelper");
        return RETURN_ERROR;
    }

    cmd = (const char *)args[ARG_CMD];
    dir = args[ARG_DIR] ? (const char *)args[ARG_DIR] : "S:";
    MakePath(user,     dir, "User-Startup");
    MakePath(whdStart, dir, "WHDLoad-Startup");
    MakePath(whdClean, dir, "WHDLoad-Cleanup");

    if (stricmp(cmd, "USERSTARTUP") == 0)
    {
        if (args[ARG_PATH])
        {
            snprintf(body, sizeof(body), "Run >NIL: \"%s\"", (const char *)args[ARG_PATH]);
            rc = SetBlock(user, body, FALSE, TRUE);
        }
        else
            PutStr((STRPTR)"InstallHelper: USERSTARTUP needs PATH\n");
    }
    else if (stricmp(cmd, "NOUSERSTARTUP") == 0)
    {
        rc = DropBlock(user);
    }
    else if (stricmp(cmd, "WHDCHECK") == 0)
    {
        rc = (WantsWHDBlock(whdStart) ? 1 : 0) | (WantsWHDBlock(whdClean) ? 2 : 0);
    }
    else if (stricmp(cmd, "WHDLOAD") == 0)
    {
        rc = RETURN_OK;
        if (WantsWHDBlock(whdStart) &&
            SetBlock(whdStart, WHD_STARTUP_LINE, TRUE, FALSE) == RETURN_FAIL)
            rc = RETURN_FAIL;
        if (WantsWHDBlock(whdClean) &&
            SetBlock(whdClean, WHD_CLEANUP_LINE, FALSE, FALSE) == RETURN_FAIL)
            rc = RETURN_FAIL;
    }
    else if (stricmp(cmd, "REMOVE") == 0)
    {
        rc = DropBlock(user);
        if (DropBlock(whdStart) != RETURN_OK) rc = RETURN_FAIL;
        if (DropBlock(whdClean) != RETURN_OK) rc = RETURN_FAIL;
    }
    else if (stricmp(cmd, "OLDLINE") == 0)
    {
        rc = CommentOld(user, FALSE);
    }
    else if (stricmp(cmd, "COMMENTOLD") == 0)
    {
        rc = CommentOld(user, TRUE);
    }
    else if (stricmp(cmd, "STOP") == 0)
    {
        rc = StopMorphSwitch();
    }
    else if (stricmp(cmd, "GETIP") == 0)
    {
        Config_LoadEx(&cfg, FALSE);
        rc = SetVar((STRPTR)"MorphSwitchIP", (STRPTR)cfg.ip, -1, GVF_GLOBAL_ONLY)
             ? RETURN_OK : RETURN_FAIL;
    }
    else if (stricmp(cmd, "SETIP") == 0)
    {
        if (args[ARG_IP])
        {
            Config_LoadEx(&cfg, FALSE);
            strncpy(cfg.ip, (const char *)args[ARG_IP], MAX_IP_LEN - 1);
            cfg.ip[MAX_IP_LEN - 1] = '\0';
            rc = Config_Save(&cfg) ? RETURN_OK : RETURN_FAIL;
        }
        else
            PutStr((STRPTR)"InstallHelper: SETIP needs IP\n");
    }
    else
    {
        Printf((STRPTR)"InstallHelper: unknown command %s\n", (ULONG)cmd);
    }

    FreeArgs(rda);
    return rc;
}
