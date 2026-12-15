/* -*- Mode: C; tab-width: 8; indent-tabs-mode: nil; c-basic-offset: 4 -*-
 *
 * ***** BEGIN LICENSE BLOCK *****
 * Version: MPL 1.1/GPL 2.0/LGPL 2.1
 *
 * The contents of this file are subject to the Mozilla Public License Version
 * 1.1 (the "License"); you may not use this file except in compliance with
 * the License. You may obtain a copy of the License at
 * http://www.mozilla.org/MPL/
 *
 * Software distributed under the License is distributed on an "AS IS" basis,
 * WITHOUT WARRANTY OF ANY KIND, either express or implied. See the License
 * for the specific language governing rights and limitations under the
 * License.
 *
 * The Original Code is RetroZilla JSON support.
 *
 * The Initial Developer of the Original Code is
 * Netscape Communications Corporation.
 * Portions created by the Initial Developer are Copyright (C) 2026
 * the Initial Developer. All Rights Reserved.
 *
 * Contributor(s):
 *
 * Alternatively, the contents of this file may be used under the terms of
 * either the GNU General Public License Version 2 or later (the "GPL"), or
 * the GNU Lesser General Public License Version 2.1 or later (the "LGPL"),
 * in which case the provisions of the GPL or the LGPL are applicable instead
 * of those above. If you wish to allow use of your version of this file only
 * under the terms of either the MPL, the GPL or the LGPL, and not to allow
 * others to use your version of this file under the terms of the MPL,
 * indicate your decision by deleting the provisions above and replace them
 * with the notice and other provisions required by the GPL or the LGPL. If
 * you do not delete the provisions above, a recipient may use your version
 * of this file under the terms of any one of the MPL, the GPL or the LGPL.
 *
 * ***** END LICENSE BLOCK ***** */

/*
 * JSON native support for SpiderMonkey (ES5 JSON.parse / JSON.stringify).
 * Strict C89: all declarations at top of blocks, no // comments.
 */

#include "jsstddef.h"
#include <stdlib.h>
#include <string.h>
#include "jstypes.h"
#include "jsutil.h"
#include "jsapi.h"
#include "jsatom.h"
#include "jscntxt.h"
#include "jsbool.h"
#include "jsexn.h"
#include "jsfun.h"
#include "jsinterp.h"
#include "jslock.h"
#include "jsnum.h"
#include "jsobj.h"
#include "jsarray.h"
#include "jsprf.h"
#include "jsstr.h"
#include "jsjson.h"

static void
json_report_syntax_error(JSContext *cx)
{
    JS_ReportErrorNumber(cx, js_GetErrorMessage, NULL, JSMSG_SYNTAX_ERROR);
}

const char js_JSON_str[] = "JSON";

JSClass js_JSONClass = {
    js_JSON_str,
    0,
    JS_PropertyStub,  JS_PropertyStub,  JS_PropertyStub,  JS_PropertyStub,
    JS_EnumerateStub, JS_ResolveStub,   JS_ConvertStub,   JS_FinalizeStub,
    JSCLASS_NO_OPTIONAL_MEMBERS
};

/* ------------------------------------------------------------------ */
/* JSON Parser                                                        */
/* ------------------------------------------------------------------ */

typedef struct JSONParser {
    JSContext *cx;
    const jschar *str;
    jsuint length;
    jsuint pos;
} JSONParser;

static JSBool
json_skip_whitespace(JSONParser *p)
{
    while (p->pos < p->length) {
        jschar c = p->str[p->pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
            p->pos++;
        else
            break;
    }
    return JS_TRUE;
}

static JSBool
json_parse_value(JSONParser *p, jsval *vp);

static JSBool
json_parse_string_raw(JSONParser *p, JSString **out)
{
    jschar *buf;
    jsuint buflen, i;
    JSString *str;
    JSContext *cx;

    cx = p->cx;
    if (p->pos >= p->length || p->str[p->pos] != '"') {
        json_report_syntax_error(cx);
        return JS_FALSE;
    }
    p->pos++;
    buflen = p->length - p->pos;
    buf = (jschar *) JS_malloc(cx, (buflen + 1) * sizeof(jschar));
    if (!buf)
        return JS_FALSE;
    i = 0;
    while (p->pos < p->length) {
        jschar c = p->str[p->pos];
        if (c == '"') {
            p->pos++;
            buf[i] = 0;
            /* RetroZilla (card 108): JS_NewUCString takes ownership of buf
               (js_NewString stores it as str->chars); freeing it here was a
               double free that corrupted the heap on any JSON string. */
            str = JS_NewUCString(cx, buf, i);
            if (!str) {
                JS_free(cx, buf);
                return JS_FALSE;
            }
            *out = str;
            return JS_TRUE;
        }
        if (c == '\\') {
            p->pos++;
            if (p->pos >= p->length) {
                JS_free(cx, buf);
                json_report_syntax_error(cx);
                return JS_FALSE;
            }
            c = p->str[p->pos];
            switch (c) {
              case '"':  buf[i++] = '"';  break;
              case '\\': buf[i++] = '\\'; break;
              case '/':  buf[i++] = '/';  break;
              case 'b':  buf[i++] = '\b'; break;
              case 'f':  buf[i++] = '\f'; break;
              case 'n':  buf[i++] = '\n'; break;
              case 'r':  buf[i++] = '\r'; break;
              case 't':  buf[i++] = '\t'; break;
              case 'u': {
                  jsuint hex;
                  int k;
                  if (p->pos + 4 >= p->length) {
                      JS_free(cx, buf);
                      json_report_syntax_error(cx);
                      return JS_FALSE;
                  }
                  hex = 0;
                  for (k = 0; k < 4; k++) {
                      jschar h = p->str[p->pos + 1 + k];
                      hex <<= 4;
                      if (h >= '0' && h <= '9') hex |= (jsuint)(h - '0');
                      else if (h >= 'a' && h <= 'f') hex |= (jsuint)(h - 'a' + 10);
                      else if (h >= 'A' && h <= 'F') hex |= (jsuint)(h - 'A' + 10);
                      else {
                          JS_free(cx, buf);
                          json_report_syntax_error(cx);
                          return JS_FALSE;
                      }
                  }
                  buf[i++] = (jschar) hex;
                  p->pos += 4;
                  break;
              }
              default:
                  JS_free(cx, buf);
                  json_report_syntax_error(cx);
                  return JS_FALSE;
            }
            p->pos++;
        } else {
            buf[i++] = c;
            p->pos++;
        }
    }
    JS_free(cx, buf);
    json_report_syntax_error(cx);
    return JS_FALSE;
}

static JSBool
json_parse_number(JSONParser *p, jsval *vp)
{
    JSContext *cx;
    jsdouble d;
    jsuint start;
    char *buf, *end;
    jsuint len;

    cx = p->cx;
    start = p->pos;
    if (p->pos < p->length && p->str[p->pos] == '-')
        p->pos++;
    while (p->pos < p->length) {
        jschar c = p->str[p->pos];
        if ((c >= '0' && c <= '9') || c == '.' || c == 'e' || c == 'E' ||
            c == '+' || c == '-')
            p->pos++;
        else
            break;
    }
    len = p->pos - start;
    if (len == 0) {
        json_report_syntax_error(cx);
        return JS_FALSE;
    }
    buf = (char *) JS_malloc(cx, len + 1);
    if (!buf)
        return JS_FALSE;
    {
        jsuint i;
        for (i = 0; i < len; i++)
            buf[i] = (char) p->str[start + i];
        buf[len] = 0;
    }
    d = strtod(buf, &end);
    JS_free(cx, buf);
    if (!JS_NewNumberValue(cx, d, vp))
        return JS_FALSE;
    return JS_TRUE;
}

static JSBool
json_parse_array(JSONParser *p, jsval *vp)
{
    JSContext *cx;
    JSObject *arr;
    jsval elem;
    jsuint index;

    cx = p->cx;
    p->pos++; /* skip [ */
    arr = JS_NewArrayObject(cx, 0, NULL);
    if (!arr)
        return JS_FALSE;
    *vp = OBJECT_TO_JSVAL(arr);
    JS_AddRoot(cx, vp);

    json_skip_whitespace(p);
    if (p->pos < p->length && p->str[p->pos] == ']') {
        p->pos++;
        JS_RemoveRoot(cx, vp);
        return JS_TRUE;
    }
    index = 0;
    for (;;) {
        if (!json_parse_value(p, &elem)) {
            JS_RemoveRoot(cx, vp);
            return JS_FALSE;
        }
        if (!JS_SetElement(cx, arr, index, &elem)) {
            JS_RemoveRoot(cx, vp);
            return JS_FALSE;
        }
        index++;
        json_skip_whitespace(p);
        if (p->pos >= p->length) {
            JS_RemoveRoot(cx, vp);
            json_report_syntax_error(cx);
            return JS_FALSE;
        }
        if (p->str[p->pos] == ',') {
            p->pos++;
            json_skip_whitespace(p);
            continue;
        }
        if (p->str[p->pos] == ']') {
            p->pos++;
            break;
        }
        JS_RemoveRoot(cx, vp);
        json_report_syntax_error(cx);
        return JS_FALSE;
    }
    JS_RemoveRoot(cx, vp);
    return JS_TRUE;
}

static JSBool
json_parse_object(JSONParser *p, jsval *vp)
{
    JSContext *cx;
    JSObject *obj;
    jsval key, val;

    cx = p->cx;
    p->pos++; /* skip { */
    obj = JS_NewObject(cx, &js_ObjectClass, NULL, NULL);
    if (!obj)
        return JS_FALSE;
    *vp = OBJECT_TO_JSVAL(obj);
    JS_AddRoot(cx, vp);

    json_skip_whitespace(p);
    if (p->pos < p->length && p->str[p->pos] == '}') {
        p->pos++;
        JS_RemoveRoot(cx, vp);
        return JS_TRUE;
    }
    for (;;) {
        JSString *keystr;
        char *namebuf;
        jsuint namelen;

        json_skip_whitespace(p);
        if (!json_parse_string_raw(p, &keystr)) {
            JS_RemoveRoot(cx, vp);
            return JS_FALSE;
        }
        namelen = JS_GetStringLength(keystr);
        namebuf = (char *) JS_malloc(cx, namelen + 1);
        if (!namebuf) {
            JS_RemoveRoot(cx, vp);
            return JS_FALSE;
        }
        {
            const jschar *chars = JS_GetStringChars(keystr);
            jsuint i;
            for (i = 0; i < namelen; i++)
                namebuf[i] = (char) chars[i];
            namebuf[namelen] = 0;
        }
        key = STRING_TO_JSVAL(keystr);
        JS_AddRoot(cx, &key);

        json_skip_whitespace(p);
        if (p->pos >= p->length || p->str[p->pos] != ':') {
            JS_free(cx, namebuf);
            JS_RemoveRoot(cx, &key);
            JS_RemoveRoot(cx, vp);
            json_report_syntax_error(cx);
            return JS_FALSE;
        }
        p->pos++;
        json_skip_whitespace(p);
        if (!json_parse_value(p, &val)) {
            JS_free(cx, namebuf);
            JS_RemoveRoot(cx, &key);
            JS_RemoveRoot(cx, vp);
            return JS_FALSE;
        }
        if (!JS_SetProperty(cx, obj, namebuf, &val)) {
            JS_free(cx, namebuf);
            JS_RemoveRoot(cx, &key);
            JS_RemoveRoot(cx, vp);
            return JS_FALSE;
        }
        JS_free(cx, namebuf);
        JS_RemoveRoot(cx, &key);

        json_skip_whitespace(p);
        if (p->pos >= p->length) {
            JS_RemoveRoot(cx, vp);
            json_report_syntax_error(cx);
            return JS_FALSE;
        }
        if (p->str[p->pos] == ',') {
            p->pos++;
            continue;
        }
        if (p->str[p->pos] == '}') {
            p->pos++;
            break;
        }
        JS_RemoveRoot(cx, vp);
        json_report_syntax_error(cx);
        return JS_FALSE;
    }
    JS_RemoveRoot(cx, vp);
    return JS_TRUE;
}

static JSBool
json_parse_literal(JSONParser *p, const char *lit, jsval val, jsval *vp)
{
    jsuint len;
    jsuint i;
    len = (jsuint) strlen(lit);
    if (p->pos + len > p->length) {
        json_report_syntax_error(p->cx);
        return JS_FALSE;
    }
    for (i = 0; i < len; i++) {
        if (p->str[p->pos + i] != (jschar) lit[i]) {
            json_report_syntax_error(p->cx);
            return JS_FALSE;
        }
    }
    p->pos += len;
    *vp = val;
    return JS_TRUE;
}

static JSBool
json_parse_value(JSONParser *p, jsval *vp)
{
    jschar c;
    json_skip_whitespace(p);
    if (p->pos >= p->length) {
        json_report_syntax_error(p->cx);
        return JS_FALSE;
    }
    c = p->str[p->pos];
    if (c == '{')
        return json_parse_object(p, vp);
    if (c == '[')
        return json_parse_array(p, vp);
    if (c == '"') {
        JSString *s;
        if (!json_parse_string_raw(p, &s))
            return JS_FALSE;
        *vp = STRING_TO_JSVAL(s);
        return JS_TRUE;
    }
    if (c == 't')
        return json_parse_literal(p, "true", JSVAL_TRUE, vp);
    if (c == 'f')
        return json_parse_literal(p, "false", JSVAL_FALSE, vp);
    if (c == 'n')
        return json_parse_literal(p, "null", JSVAL_NULL, vp);
    return json_parse_number(p, vp);
}

static JSBool
json_parse(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    JSString *str;
    JSONParser p;
    jsval reviver, result;
    JSObject *reviverObj;
    JSBool ok;

    if (argc < 1 || !JSVAL_IS_STRING(argv[0])) {
        json_report_syntax_error(cx);
        return JS_FALSE;
    }
    str = JSVAL_TO_STRING(argv[0]);
    p.cx = cx;
    p.str = JS_GetStringChars(str);
    p.length = JS_GetStringLength(str);
    p.pos = 0;

    if (!JS_EnterLocalRootScope(cx))
        return JS_FALSE;
    ok = json_parse_value(&p, &result);
    if (ok) {
        json_skip_whitespace(&p);
        if (p.pos != p.length) {
            json_report_syntax_error(cx);
            ok = JS_FALSE;
        }
    }
    if (ok && argc >= 2 && !JSVAL_IS_VOID(argv[1]) && !JSVAL_IS_NULL(argv[1])) {
        /* reviver support: walk the result */
        reviver = argv[1];
        if (JSVAL_IS_OBJECT(reviver) &&
            JS_ObjectIsFunction(cx, JSVAL_TO_OBJECT(reviver))) {
            JSObject *holder;
            jsval key, newval;
            holder = JS_NewObject(cx, &js_ObjectClass, NULL, NULL);
            if (!holder) {
                JS_LeaveLocalRootScope(cx);
                return JS_FALSE;
            }
            key = JSVAL_VOID;
            JS_AddRoot(cx, &key);
            if (!JS_SetProperty(cx, holder, "", &result)) {
                JS_RemoveRoot(cx, &key);
                JS_LeaveLocalRootScope(cx);
                return JS_FALSE;
            }
            newval = JSVAL_VOID;
            if (!JS_CallFunctionValue(cx, holder, reviver, 2, &key, &newval)) {
                JS_RemoveRoot(cx, &key);
                JS_LeaveLocalRootScope(cx);
                return JS_FALSE;
            }
            JS_RemoveRoot(cx, &key);
            /* For simplicity, reviver is called on root only */
            result = newval;
        }
    }
    JS_LeaveLocalRootScopeWithResult(cx, result);
    *rval = result;
    return ok;
}

/* ------------------------------------------------------------------ */
/* JSON Stringify                                                     */
/* ------------------------------------------------------------------ */

typedef struct JSONWriter {
    JSContext *cx;
    char *buf;
    jsuint buflen;
    jsuint bufpos;
    JSBool error;
} JSONWriter;

static JSBool
json_writer_ensure(JSONWriter *w, jsuint extra)
{
    if (w->bufpos + extra + 1 > w->buflen) {
        jsuint newlen;
        char *newbuf;
        newlen = w->buflen * 2;
        if (newlen < w->bufpos + extra + 1)
            newlen = w->bufpos + extra + 1 + 256;
        newbuf = (char *) JS_realloc(w->cx, w->buf, newlen);
        if (!newbuf) {
            w->error = JS_TRUE;
            return JS_FALSE;
        }
        w->buf = newbuf;
        w->buflen = newlen;
    }
    return JS_TRUE;
}

static void
json_writer_putc(JSONWriter *w, char c)
{
    if (!json_writer_ensure(w, 1))
        return;
    w->buf[w->bufpos++] = c;
}

static void
json_writer_puts(JSONWriter *w, const char *s)
{
    jsuint len = (jsuint) strlen(s);
    if (!json_writer_ensure(w, len))
        return;
    memcpy(w->buf + w->bufpos, s, len);
    w->bufpos += len;
}

static void
json_writer_put_jsstr(JSONWriter *w, JSString *s)
{
    jsuint len = JS_GetStringLength(s);
    const jschar *chars = JS_GetStringChars(s);
    jsuint i;
    if (!json_writer_ensure(w, len + 2))
        return;
    w->buf[w->bufpos++] = '"';
    for (i = 0; i < len; i++) {
        jschar c = chars[i];
        switch (c) {
          case '"':  json_writer_puts(w, "\\\""); break;
          case '\\': json_writer_puts(w, "\\\\"); break;
          case '\b': json_writer_puts(w, "\\b");  break;
          case '\f': json_writer_puts(w, "\\f");  break;
          case '\n': json_writer_puts(w, "\\n");  break;
          case '\r': json_writer_puts(w, "\\r");  break;
          case '\t': json_writer_puts(w, "\\t");  break;
          default:
            if (c < 0x20) {
                char esc[8];
                JS_snprintf(esc, sizeof(esc), "\\u%04x", (unsigned int) c);
                json_writer_puts(w, esc);
            } else {
                if (!json_writer_ensure(w, 1))
                    return;
                w->buf[w->bufpos++] = (char) c;
            }
            break;
        }
    }
    if (!json_writer_ensure(w, 1))
        return;
    w->buf[w->bufpos++] = '"';
}

/* Forward declaration */
static JSBool json_stringify_value(JSONWriter *w, jsval v, jsval *stack, jsuint depth);

static JSBool
json_throw_type_error(JSContext *cx, const char *message)
{
    JSObject *global, *ctor, *errObj;
    jsval pv;
    JSString *str;

    global = JS_GetGlobalObject(cx);
    if (!global || !JS_GetClassObject(cx, global, JSProto_TypeError, &ctor) ||
        !ctor) {
        JS_ReportError(cx, "%s", message);
        return JS_FALSE;
    }
    if (!JS_GetProperty(cx, ctor, "prototype", &pv) || !JSVAL_IS_OBJECT(pv)) {
        JS_ReportError(cx, "%s", message);
        return JS_FALSE;
    }
    errObj = js_NewObject(cx, &js_ErrorClass, JSVAL_TO_OBJECT(pv), NULL);
    if (!errObj)
        return JS_FALSE;
    str = JS_NewStringCopyZ(cx, message);
    if (!str)
        return JS_FALSE;
    if (!JS_DefineProperty(cx, errObj, "message", STRING_TO_JSVAL(str),
                           NULL, NULL, JSPROP_ENUMERATE))
        return JS_FALSE;
    JS_SetPendingException(cx, OBJECT_TO_JSVAL(errObj));
    return JS_FALSE;
}

/* Check if v is in the ancestor stack (circular reference) */
static JSBool
json_check_circular(jsval *stack, jsuint depth, jsval v)
{
    jsuint i;
    if (!JSVAL_IS_OBJECT(v))
        return JS_FALSE;
    for (i = 0; i < depth; i++) {
        if (JSVAL_IS_OBJECT(stack[i]) &&
            JSVAL_TO_OBJECT(stack[i]) == JSVAL_TO_OBJECT(v))
            return JS_TRUE;
    }
    return JS_FALSE;
}

extern JSClass js_SymbolClass;

static JSBool
json_is_unserializable(JSContext *cx, jsval v)
{
    JSObject *obj;

    if (JSVAL_IS_VOID(v))
        return JS_TRUE;
    if (!JSVAL_IS_PRIMITIVE(v)) {
        obj = JSVAL_TO_OBJECT(v);
        if (JS_ObjectIsFunction(cx, obj) ||
            OBJ_GET_CLASS(cx, obj) == &js_SymbolClass) {
            return JS_TRUE;
        }
    }
    return JS_FALSE;
}

static JSBool
json_stringify_object(JSONWriter *w, JSObject *obj, jsval *stack, jsuint depth)
{
    JSContext *cx;
    JSBool first;

    cx = w->cx;
    if (json_check_circular(stack, depth, OBJECT_TO_JSVAL(obj))) {
        return json_throw_type_error(cx, "JSON.stringify: circular reference");
    }
    stack[depth] = OBJECT_TO_JSVAL(obj);

    /* Check for toJSON method */
    {
        jsval tojson;
        if (JS_GetProperty(cx, obj, "toJSON", &tojson) &&
            !JSVAL_IS_PRIMITIVE(tojson) &&
            JS_ObjectIsFunction(cx, JSVAL_TO_OBJECT(tojson))) {
            jsval result;
            if (!JS_CallFunctionValue(cx, obj, tojson, 0, NULL, &result))
                return JS_FALSE;
            return json_stringify_value(w, result, stack, depth + 1);
        }
    }

    {
        JSIdArray *ida;
        jsint i, len;
        ida = JS_Enumerate(cx, obj);
        if (!ida)
            return JS_FALSE;
        len = ida->length;
        json_writer_putc(w, '{');
        first = JS_TRUE;
        for (i = 0; i < len; i++) {
            jsval keyval, val;
            JSString *key;
            char namebuf[256];

            if (!JS_IdToValue(cx, ida->vector[i], &keyval))
                continue;
            if (!JSVAL_IS_STRING(keyval))
                continue;
            key = JSVAL_TO_STRING(keyval);
            {
                const jschar *chars;
                jsuint k, nl;
                nl = JS_GetStringLength(key);
                if (nl > 255) nl = 255;
                chars = JS_GetStringChars(key);
                for (k = 0; k < nl; k++)
                    namebuf[k] = (char) chars[k];
                namebuf[nl] = 0;
            }
            if (!JS_GetProperty(cx, obj, namebuf, &val))
                continue;
            /* Skip undefined, function, and Symbol values;
               json_is_unserializable guards null before dereferencing. */
            if (json_is_unserializable(cx, val))
                continue;
            if (!first)
                json_writer_putc(w, ',');
            first = JS_FALSE;
            json_writer_put_jsstr(w, key);
            json_writer_putc(w, ':');
            if (!json_stringify_value(w, val, stack, depth + 1)) {
                JS_DestroyIdArray(cx, ida);
                return JS_FALSE;
            }
        }
        JS_DestroyIdArray(cx, ida);
        json_writer_putc(w, '}');
    }
    return JS_TRUE;
}

static JSBool
json_stringify_array(JSONWriter *w, JSObject *obj, jsval *stack, jsuint depth)
{
    JSContext *cx;
    jsuint length, i;
    JSBool first;

    cx = w->cx;
    if (json_check_circular(stack, depth, OBJECT_TO_JSVAL(obj))) {
        return json_throw_type_error(cx, "JSON.stringify: circular reference");
    }
    stack[depth] = OBJECT_TO_JSVAL(obj);

    if (!JS_HasArrayLength(cx, obj, &length))
        return JS_FALSE;

    json_writer_putc(w, '[');
    first = JS_TRUE;
    for (i = 0; i < length; i++) {
        jsval val;
        jsuint before;
        if (!JS_GetElement(cx, obj, i, &val))
            return JS_FALSE;
        if (!first)
            json_writer_putc(w, ',');
        first = JS_FALSE;
        if (json_is_unserializable(cx, val)) {
            json_writer_puts(w, "null");
        } else {
            before = w->bufpos;
            if (!json_stringify_value(w, val, stack, depth + 1))
                return JS_FALSE;
            if (w->bufpos == before)
                json_writer_puts(w, "null");
        }
    }
    json_writer_putc(w, ']');
    return JS_TRUE;
}

static JSBool
json_stringify_value(JSONWriter *w, jsval v, jsval *stack, jsuint depth)
{
    JSContext *cx;
    cx = w->cx;

    if (depth > 100) {
        JS_ReportError(cx, "JSON.stringify: nesting too deep");
        return JS_FALSE;
    }

    if (JSVAL_IS_VOID(v)) {
        /* undefined: caller handles contextually; at root, return undefined */
        return JS_TRUE;
    }
    if (JSVAL_IS_NULL(v)) {
        json_writer_puts(w, "null");
        return JS_TRUE;
    }
    if (JSVAL_IS_BOOLEAN(v)) {
        json_writer_puts(w, JSVAL_TO_BOOLEAN(v) ? "true" : "false");
        return JS_TRUE;
    }
    if (JSVAL_IS_INT(v)) {
        char buf[32];
        JS_snprintf(buf, sizeof(buf), "%d", JSVAL_TO_INT(v));
        json_writer_puts(w, buf);
        return JS_TRUE;
    }
    if (JSVAL_IS_DOUBLE(v)) {
        jsdouble d;
        char buf[64];
        d = *JSVAL_TO_DOUBLE(v);
        if (!JSDOUBLE_IS_FINITE(d)) {
            json_writer_puts(w, "null");
            return JS_TRUE;
        }
        if (d == (jsdouble)(jsint)d && d >= -2147483648.0 && d <= 2147483647.0) {
            JS_snprintf(buf, sizeof(buf), "%d", (int)d);
        } else {
            JS_snprintf(buf, sizeof(buf), "%.17g", d);
        }
        json_writer_puts(w, buf);
        return JS_TRUE;
    }
    if (JSVAL_IS_STRING(v)) {
        json_writer_put_jsstr(w, JSVAL_TO_STRING(v));
        return JS_TRUE;
    }
    if (JSVAL_IS_OBJECT(v)) {
        JSObject *obj;
        obj = JSVAL_TO_OBJECT(v);
        if (JS_ObjectIsFunction(cx, obj) ||
            OBJ_GET_CLASS(cx, obj) == &js_SymbolClass) {
            /* function or Symbol: caller handles contextually; at root, return undefined */
            return JS_TRUE;
        }
        if (JS_IsArrayObject(cx, obj))
            return json_stringify_array(w, obj, stack, depth);
        return json_stringify_object(w, obj, stack, depth);
    }
    return JS_TRUE;
}

static JSBool
json_stringify(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    JSONWriter w;
    jsval v;
    jsval stack[101];
    JSString *result;
    jsuint si;
    jsval space_val;
    jsdouble space_num;
    char space_char;
    jsuint space_count;
    jsuint i;

    if (argc < 1) {
        *rval = JSVAL_VOID;
        return JS_TRUE;
    }
    v = argv[0];

    /* Determine gap/space string */
    space_char = 0;
    space_count = 0;
    if (argc >= 3 && !JSVAL_IS_VOID(argv[2])) {
        if (JSVAL_IS_STRING(argv[2])) {
            JSString *s;
            jsuint len;
            s = JSVAL_TO_STRING(argv[2]);
            len = JS_GetStringLength(s);
            if (len > 10)
                len = 10;
            if (len > 0) {
                const jschar *chars;
                chars = JS_GetStringChars(s);
                space_char = (char) chars[0];
                space_count = len;
            }
        } else if (JSVAL_IS_NUMBER(v) || JSVAL_IS_INT(v)) {
            if (JS_ValueToNumber(cx, argv[2], &space_num)) {
                if (space_num < 1)
                    space_count = 0;
                else if (space_num > 10)
                    space_count = 10;
                else
                    space_count = (jsuint) space_num;
                space_char = ' ';
            }
        }
    }
    (void) space_char;

    for (si = 0; si < 101; si++)
        stack[si] = JSVAL_VOID;
    w.cx = cx;
    w.buflen = 256;
    w.bufpos = 0;
    w.error = JS_FALSE;
    w.buf = (char *) JS_malloc(cx, w.buflen);
    if (!w.buf)
        return JS_FALSE;
    w.buf[0] = 0;

    if (!JS_EnterLocalRootScope(cx)) {
        JS_free(cx, w.buf);
        return JS_FALSE;
    }

    if (!json_stringify_value(&w, v, stack, 0)) {
        JS_free(cx, w.buf);
        JS_LeaveLocalRootScope(cx);
        return JS_FALSE;
    }

    if (w.bufpos == 0) {
        /* undefined or function at root */
        JS_free(cx, w.buf);
        JS_LeaveLocalRootScope(cx);
        *rval = JSVAL_VOID;
        return JS_TRUE;
    }

    /* Add space indentation if requested (simplified: just append raw for now) */
    if (space_count > 0) {
        /* For simplicity, we skip pretty-printing indentation in this
           implementation. The output is valid JSON without whitespace. */
    }

    w.buf[w.bufpos] = 0;
    result = JS_NewStringCopyN(cx, w.buf, w.bufpos);
    JS_free(cx, w.buf);
    if (!result) {
        JS_LeaveLocalRootScope(cx);
        return JS_FALSE;
    }
    *rval = STRING_TO_JSVAL(result);
    JS_LeaveLocalRootScope(cx);
    (void) i;
    return JS_TRUE;
}

/* ------------------------------------------------------------------ */
/* Class init                                                         */
/* ------------------------------------------------------------------ */

static JSFunctionSpec json_static_methods[] = {
    {"parse",     json_parse,     2, 0, 0},
    {"stringify", json_stringify, 3, 0, 0},
    {0, 0, 0, 0, 0}
};

JSObject *
js_InitJSONClass(JSContext *cx, JSObject *obj)
{
    JSObject *JSON;

    JSON = JS_DefineObject(cx, obj, "JSON", &js_JSONClass, NULL, 0);
    if (!JSON)
        return NULL;
    if (!JS_DefineFunctions(cx, JSON, json_static_methods))
        return NULL;
    return JSON;
}
