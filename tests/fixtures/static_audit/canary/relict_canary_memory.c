/*
 * Static audit canary: DELIBERATELY VULNERABLE CODE. Never built into
 * RetroZilla (no Makefile.in lists it). See README.md in this directory.
 * Each planted bug is marked RELICT-CANARY:<id> on the line analyzers report.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "prtypes.h"
#include "prmem.h"
#include "prprf.h"

typedef struct RelictRecord {
    PRUint32 len;
    char data[16];
} RelictRecord;

/* A host name from an HTTP header copied into a fixed stack buffer. */
int relict_canary_header_host(const char *header_value)
{
    char host[16];
    strcpy(host, header_value); /* RELICT-CANARY:strcpy-unbounded */
    return (int) strlen(host);
}

/* A constant copy that always overruns its stack buffer. */
int relict_canary_stack_overflow(void)
{
    char tag[8];
    strcpy(tag, "this-tag-is-far-longer-than-eight-bytes"); /* RELICT-CANARY:stack-overflow-const */
    return tag[0];
}

/* One byte written past the end of a 16-byte heap block. */
char *relict_canary_heap_oob(void)
{
    char *p;
    p = (char *) malloc(16);
    if (!p)
        return NULL;
    memset(p, 'A', 16);
    p[16] = '\0'; /* RELICT-CANARY:heap-oob-write */
    return p;
}

/* Image dimensions from an untrusted header multiplied into a 32-bit size. */
PRUint8 *relict_canary_alloc_overflow(const PRUint8 *hdr)
{
    PRUint32 width;
    PRUint32 height;
    PRUint8 *pixels;
    width = ((PRUint32) hdr[0] << 8) | hdr[1];
    height = ((PRUint32) hdr[2] << 8) | hdr[3];
    pixels = (PRUint8 *) malloc(width * height * 4); /* RELICT-CANARY:alloc-int-overflow */
    if (!pixels)
        return NULL;
    pixels[0] = 0;
    return pixels;
}

/* NSPR allocator with an attacker-controlled element count. */
char *relict_canary_nspr_alloc_overflow(PRUint32 count, PRUint32 size)
{
    char *table;
    table = (char *) PR_Malloc(count * size); /* RELICT-CANARY:nspr-alloc-int-overflow */
    if (!table)
        return NULL;
    table[0] = 0;
    return table;
}

PRUint32 relict_canary_use_after_free(void)
{
    RelictRecord *rec;
    rec = (RelictRecord *) malloc(sizeof(RelictRecord));
    if (!rec)
        return 0;
    rec->len = 4;
    free(rec);
    return rec->len; /* RELICT-CANARY:use-after-free */
}

void relict_canary_double_free(void)
{
    char *buf;
    buf = (char *) malloc(32);
    if (!buf)
        return;
    buf[0] = 0;
    free(buf);
    free(buf); /* RELICT-CANARY:double-free */
}

void relict_canary_double_free_nspr(PRUint32 n)
{
    char *buf;
    buf = (char *) PR_Malloc(32);
    if (!buf)
        return;
    buf[0] = 0;
    if (n > 4)
        PR_Free(buf);
    PR_Free(buf); /* RELICT-CANARY:double-free-nspr */
}

/* A server-supplied message used as the format string. */
void relict_canary_format(const char *server_message)
{
    printf(server_message); /* RELICT-CANARY:format-nonliteral */
}

void relict_canary_format_nspr(char *out, PRUint32 outlen, const char *server_message)
{
    PR_snprintf(out, outlen, server_message); /* RELICT-CANARY:format-nonliteral-nspr */
}

int relict_canary_scanf(const char *line)
{
    char name[16];
    int n;
    n = 0;
    if (sscanf(line, "%s %d", name, &n) != 2) /* RELICT-CANARY:scanf-unbounded */
        return -1;
    return n + name[0];
}

/* Only an upper bound is checked: a negative length becomes a huge size_t. */
void relict_canary_signed_len(char *dst, const char *src, PRInt32 len)
{
    if (len > 64)
        return;
    memcpy(dst, src, len); /* RELICT-CANARY:memcpy-signed-length */
}

void relict_canary_alloca(const char *src, PRUint32 len)
{
    char *tmp;
    tmp = (char *) alloca(len); /* RELICT-CANARY:alloca-variable */
    memcpy(tmp, src, len);
    puts(tmp);
}

char *relict_canary_unchecked_alloc(const char *src, PRUint32 n)
{
    char *copy;
    copy = (char *) PR_Malloc(n); /* RELICT-CANARY:unchecked-alloc */
    memcpy(copy, src, n);
    return copy;
}

int relict_canary_uninit(int flag, char *dst, const char *src)
{
    PRUint32 n;
    if (flag)
        n = 8;
    memcpy(dst, src, n); /* RELICT-CANARY:uninit-length */
    return (int) n;
}
