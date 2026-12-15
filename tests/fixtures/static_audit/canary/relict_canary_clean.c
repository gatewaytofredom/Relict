/*
 * Static audit canary negative control: the safe equivalent of every planted
 * bug in relict_canary_memory.c and relict_canary_js.c. It must produce no gating
 * finding. Never built into RetroZilla. See README.md in this directory.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "prtypes.h"
#include "prmem.h"
#include "prprf.h"
#include "plstr.h"
#include "jsapi.h"
#include "jscntxt.h"

typedef struct RelictCleanRecord {
    PRUint32 len;
    char data[16];
} RelictCleanRecord;

int relict_clean_header_host(const char *header_value, char *host, PRUint32 hostlen)
{
    if (!header_value || !host || hostlen == 0)
        return -1;
    PL_strncpyz(host, header_value, hostlen);
    return 0;
}

PRUint8 *relict_clean_alloc(PRUint32 width, PRUint32 height)
{
    PRUint8 *pixels;
    if (width == 0 || height == 0 || width > PR_UINT32_MAX / 4 / height)
        return NULL;
    pixels = (PRUint8 *) malloc(width * height * 4);
    if (!pixels)
        return NULL;
    pixels[0] = 0;
    return pixels;
}

PRUint32 relict_clean_free(void)
{
    RelictCleanRecord *rec;
    PRUint32 value;
    rec = (RelictCleanRecord *) malloc(sizeof(RelictCleanRecord));
    if (!rec)
        return 0;
    rec->len = 4;
    value = rec->len;
    free(rec);
    rec = NULL;
    return value;
}

void relict_clean_format(const char *server_message)
{
    printf("%s", server_message);
}

void relict_clean_format_nspr(char *out, PRUint32 outlen, const char *server_message)
{
    PR_snprintf(out, outlen, "%s", server_message);
}

int relict_clean_scanf(const char *line)
{
    char name[16];
    int n;
    n = 0;
    if (sscanf(line, "%15s %d", name, &n) != 2)
        return -1;
    return n + name[0];
}

void relict_clean_signed_len(char *dst, const char *src, PRInt32 len)
{
    if (len < 0 || len > 64)
        return;
    memcpy(dst, src, (size_t) len);
}

char *relict_clean_checked_alloc(const char *src, PRUint32 n)
{
    char *copy;
    copy = (char *) PR_Malloc(n);
    if (!copy)
        return NULL;
    memcpy(copy, src, n);
    return copy;
}

JSString *relict_clean_rooted(JSContext *cx)
{
    JSString *left;
    JSString *right;
    JSString *result;
    if (!JS_EnterLocalRootScope(cx))
        return NULL;
    left = JS_NewStringCopyZ(cx, "left");
    right = JS_NewStringCopyZ(cx, "right");
    result = (left && right) ? JS_ConcatStrings(cx, left, right) : NULL;
    JS_LeaveLocalRootScope(cx);
    return result;
}

JSBool relict_clean_root_balanced(JSContext *cx, JSObject *obj, jsval *rval)
{
    jsval v;
    JSTempValueRooter tvr;
    v = JSVAL_VOID;
    JS_PUSH_TEMP_ROOT(cx, 1, &v, &tvr);
    if (!JS_GetElement(cx, obj, 0, &v)) {
        JS_POP_TEMP_ROOT(cx, &tvr);
        return JS_FALSE;
    }
    *rval = v;
    JS_POP_TEMP_ROOT(cx, &tvr);
    return JS_TRUE;
}
