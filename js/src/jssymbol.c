/* RetroZilla (card 042): Symbol shim and the @@iterator protocol used by
   for..of.  Strict C89: all declarations at the top of a block. */

#include "jsstddef.h"
#include <stdlib.h>
#include <string.h>
#include "jstypes.h"
#include "jsutil.h"
#include "jsapi.h"
#include "jsatom.h"
#include "jscntxt.h"
#include "jsfun.h"
#include "jsobj.h"
#include "jsstr.h"
#include "jsinterp.h"
#include "jssymbol.h"

static JSBool
symbol_convert(JSContext *cx, JSObject *obj, JSType type, jsval *vp)
{
    (void)obj;
    (void)vp;
    if (type == JSTYPE_VOID || type == JSTYPE_NUMBER) {
        JS_ReportErrorNumber(cx, js_GetErrorMessage, NULL,
                             JSMSG_CANT_CONVERT_TO, "Symbol",
                             type == JSTYPE_NUMBER ? "number" : "primitive");
        return JS_FALSE;
    }
    return JS_TRUE;
}

/* RetroZilla (ES2016): exported so jsobj.c can recognize symbol-keyed
   properties in Object.getOwnPropertySymbols. */
JSClass js_SymbolClass = {
    "Symbol",
    0,
    JS_PropertyStub,   /* addProperty */
    JS_PropertyStub,   /* delProperty */
    JS_PropertyStub,   /* getProperty */
    JS_PropertyStub,   /* setProperty */
    JS_EnumerateStub,
    JS_ResolveStub,
    symbol_convert,
    JS_FinalizeStub
};

static JSBool
is_symbol_val(JSContext *cx, jsval v)
{
    JSObject *o;

    if (!JSVAL_IS_OBJECT(v))
        return JS_FALSE;
    o = JSVAL_TO_OBJECT(v);
    return o != NULL && OBJ_GET_CLASS(cx, o) == &js_SymbolClass;
}

static JSBool
symbol_toString(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                jsval *rval)
{
    jsval desc;
    JSString *ds, *s;
    jsid descId;

    (void)argc;
    (void)argv;
    descId = ATOM_TO_JSID(js_Atomize(cx, "description", 11, 0));
    if (!OBJ_GET_PROPERTY(cx, obj, descId, &desc))
        return JS_FALSE;
    if (JSVAL_IS_VOID(desc)) {
        s = JS_NewStringCopyZ(cx, "Symbol()");
        if (!s)
            return JS_FALSE;
        *rval = STRING_TO_JSVAL(s);
        return JS_TRUE;
    }
    ds = js_ValueToString(cx, desc);
    if (!ds)
        return JS_FALSE;
    /* RetroZilla (card 108): build "Symbol(<desc>)" in one buffer; the
       previous js_ConcatStrings chain produced garbled output. */
    {
        jsuint dl = JS_GetStringLength(ds);
        jschar *out = (jschar *) JS_malloc(cx, (dl + 9) * sizeof(jschar));
        const jschar *dc;
        jsuint i;
        if (!out)
            return JS_FALSE;
        out[0] = 'S'; out[1] = 'y'; out[2] = 'm'; out[3] = 'b'; out[4] = 'o';
        out[5] = 'l'; out[6] = '(';
        dc = JS_GetStringChars(ds);
        for (i = 0; i < dl; i++)
            out[7 + i] = dc[i];
        out[7 + dl] = ')';
        out[8 + dl] = 0;
        s = JS_NewUCString(cx, out, dl + 8); /* takes ownership of out */
        if (!s) {
            JS_free(cx, out);
            return JS_FALSE;
        }
    }
    *rval = STRING_TO_JSVAL(s);
    return JS_TRUE;
}

static JSBool
symbol_create(JSContext *cx, jsval desc, jsval *rval)
{
    JSObject *sym;
    jsval id;
    jsid idId, descId;
    JSTempValueRooter tvr;
    static jsint symCounter = 0;

    sym = js_NewObject(cx, &js_SymbolClass, NULL, NULL);
    if (!sym)
        return JS_FALSE;
    JS_PUSH_TEMP_ROOT_OBJECT(cx, sym, &tvr);
    id = INT_TO_JSVAL(++symCounter);
    idId = ATOM_TO_JSID(js_Atomize(cx, "$id", 3, 0));
    descId = ATOM_TO_JSID(js_Atomize(cx, "description", 11, 0));
    if (!OBJ_DEFINE_PROPERTY(cx, sym, idId, id, NULL, NULL,
                             JSPROP_PERMANENT, NULL) ||
        !OBJ_DEFINE_PROPERTY(cx, sym, descId, desc, NULL, NULL,
                             JSPROP_READONLY | JSPROP_PERMANENT, NULL) ||
        !JS_DefineFunction(cx, sym, "toString", symbol_toString, 0, 0)) {
        JS_POP_TEMP_ROOT(cx, &tvr);
        return JS_FALSE;
    }
    JS_POP_TEMP_ROOT(cx, &tvr);
    *rval = OBJECT_TO_JSVAL(sym);
    return JS_TRUE;
}

static JSBool
js_SymbolConstructor(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                     jsval *rval)
{
    jsval desc;
    JSString *ds;

    (void)obj;
    if (cx->fp && (cx->fp->flags & JSFRAME_CONSTRUCTING)) {
        JS_ReportErrorNumber(cx, js_GetErrorMessage, NULL,
                             JSMSG_NOT_CONSTRUCTOR, "Symbol");
        return JS_FALSE;
    }
    if (argc > 0 && !JSVAL_IS_VOID(argv[0])) {
        if (is_symbol_val(cx, argv[0])) {
            JS_ReportErrorNumber(cx, js_GetErrorMessage, NULL,
                                 JSMSG_CANT_CONVERT_TO, "Symbol", "string");
            return JS_FALSE;
        }
        ds = js_ValueToString(cx, argv[0]);
        if (!ds)
            return JS_FALSE;
        desc = STRING_TO_JSVAL(ds);
    } else {
        desc = JSVAL_VOID;
    }
    return symbol_create(cx, desc, rval);
}

/* Symbol.for(key): global registry stored as a hidden property on the
   Symbol function object. */
static JSBool
symbol_for(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    JSObject *registry, *sym;
    jsval roots[3];
    JSString *key;
    jsid regId, keyId, keyPropId;
    JSTempValueRooter tvr;

    if (argc > 0 && is_symbol_val(cx, argv[0])) {
        JS_ReportErrorNumber(cx, js_GetErrorMessage, NULL,
                             JSMSG_CANT_CONVERT_TO, "Symbol", "string");
        return JS_FALSE;
    }

    roots[0] = JSVAL_VOID; /* registry */
    roots[1] = JSVAL_VOID; /* keyv */
    roots[2] = JSVAL_VOID; /* v */
    JS_PUSH_TEMP_ROOT(cx, 3, roots, &tvr);

    regId = ATOM_TO_JSID(js_Atomize(cx, "$registry", 9, 0));
    if (!OBJ_GET_PROPERTY(cx, obj, regId, &roots[0])) {
        JS_POP_TEMP_ROOT(cx, &tvr);
        return JS_FALSE;
    }
    if (JSVAL_IS_VOID(roots[0]) || JSVAL_IS_NULL(roots[0])) {
        registry = js_NewObject(cx, &js_ObjectClass, NULL, NULL);
        if (!registry) {
            JS_POP_TEMP_ROOT(cx, &tvr);
            return JS_FALSE;
        }
        roots[0] = OBJECT_TO_JSVAL(registry);
        if (!OBJ_DEFINE_PROPERTY(cx, obj, regId, roots[0], NULL, NULL,
                                 JSPROP_PERMANENT, NULL)) {
            JS_POP_TEMP_ROOT(cx, &tvr);
            return JS_FALSE;
        }
    } else {
        registry = JSVAL_TO_OBJECT(roots[0]);
    }
    key = js_ValueToString(cx, argc > 0 ? argv[0] : JSVAL_VOID);
    if (!key) {
        JS_POP_TEMP_ROOT(cx, &tvr);
        return JS_FALSE;
    }
    roots[1] = STRING_TO_JSVAL(key);
    keyId = ATOM_TO_JSID(js_Atomize(cx, JS_GetStringBytes(key),
                                    JS_GetStringLength(key), 0));
    if (OBJ_GET_PROPERTY(cx, registry, keyId, &roots[2]) &&
        JSVAL_IS_OBJECT(roots[2])) {
        *rval = roots[2];
        JS_POP_TEMP_ROOT(cx, &tvr);
        return JS_TRUE;
    }
    /* create and register */
    if (!symbol_create(cx, roots[1], &roots[2])) {
        JS_POP_TEMP_ROOT(cx, &tvr);
        return JS_FALSE;
    }
    sym = JSVAL_TO_OBJECT(roots[2]);
    if (!OBJ_DEFINE_PROPERTY(cx, registry, keyId, roots[2], NULL, NULL,
                             JSPROP_PERMANENT, NULL)) {
        JS_POP_TEMP_ROOT(cx, &tvr);
        return JS_FALSE;
    }
    /* remember the key on the symbol for Symbol.keyFor */
    keyPropId = ATOM_TO_JSID(js_Atomize(cx, "$key", 4, 0));
    if (!OBJ_DEFINE_PROPERTY(cx, sym, keyPropId, roots[1], NULL, NULL,
                             JSPROP_PERMANENT, NULL)) {
        JS_POP_TEMP_ROOT(cx, &tvr);
        return JS_FALSE;
    }
    *rval = roots[2];
    JS_POP_TEMP_ROOT(cx, &tvr);
    return JS_TRUE;
}

static JSBool
symbol_keyFor(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
              jsval *rval)
{
    JSObject *sym;
    jsval v;
    jsid keyId;

    (void)obj;
    if (argc == 0 || !is_symbol_val(cx, argv[0])) {
        JS_ReportErrorNumber(cx, js_GetErrorMessage, NULL,
                             JSMSG_CANT_CONVERT_TO, "value", "symbol");
        return JS_FALSE;
    }
    sym = JSVAL_TO_OBJECT(argv[0]);
    keyId = ATOM_TO_JSID(js_Atomize(cx, "$key", 4, 0));
    if (!OBJ_GET_PROPERTY(cx, sym, keyId, &v)) {
        *rval = JSVAL_VOID;
        return JS_TRUE;
    }
    *rval = v;
    return JS_TRUE;
}

/* ---- @@iterator protocol (well-known string key "@@iterator") ---- */

static JSBool
iterator_next(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
              jsval *rval)
{
    jsval arrv, iv, val, donev, valuev;
    JSObject *arr, *res;
    jsid arrId, iId, doneId, valueId;
    jsuint i, len;
    JSBool ok;

    arrId = ATOM_TO_JSID(js_Atomize(cx, "$arr", 4, 0));
    iId = ATOM_TO_JSID(js_Atomize(cx, "$i", 2, 0));
    doneId = ATOM_TO_JSID(js_Atomize(cx, "done", 4, 0));
    valueId = ATOM_TO_JSID(js_Atomize(cx, "value", 5, 0));

    if (!OBJ_GET_PROPERTY(cx, obj, arrId, &arrv) ||
        !OBJ_GET_PROPERTY(cx, obj, iId, &iv))
        return JS_FALSE;
    arr = JSVAL_TO_OBJECT(arrv);
    i = (jsuint)JSVAL_TO_INT(iv);
    if (!js_GetLengthProperty(cx, arr, &len))
        return JS_FALSE;

    res = js_NewObject(cx, &js_ObjectClass, NULL, NULL);
    if (!res)
        return JS_FALSE;
    *rval = OBJECT_TO_JSVAL(res);
    if (i >= len) {
        donev = JSVAL_TRUE;
        valuev = JSVAL_VOID;
    } else {
        donev = JSVAL_FALSE;
        if (!OBJ_GET_PROPERTY(cx, arr, INT_TO_JSID((jsint)i), &val))
            return JS_FALSE;
        valuev = val;
        iv = INT_TO_JSVAL((jsint)(i + 1));
        if (!OBJ_SET_PROPERTY(cx, obj, iId, &iv))
            return JS_FALSE;
    }
    ok = OBJ_DEFINE_PROPERTY(cx, res, doneId, donev, NULL, NULL, 0, NULL) &&
         OBJ_DEFINE_PROPERTY(cx, res, valueId, valuev, NULL, NULL, 0, NULL);
    if (!ok)
        return JS_FALSE;
    *rval = OBJECT_TO_JSVAL(res);
    return JS_TRUE;
}

/* Array.prototype["@@iterator"] / String.prototype["@@iterator"] */
static JSBool
iterable_iterator(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                  jsval *rval)
{
    JSObject *it;
    jsval thisv, zero;
    jsid arrId, iId, nextId;

    /* obj is the |this| value (the array or string wrapper) */
    thisv = OBJECT_TO_JSVAL(obj);
    it = js_NewObject(cx, &js_ObjectClass, NULL, NULL);
    if (!it)
        return JS_FALSE;
    arrId = ATOM_TO_JSID(js_Atomize(cx, "$arr", 4, 0));
    iId = ATOM_TO_JSID(js_Atomize(cx, "$i", 2, 0));
    nextId = ATOM_TO_JSID(js_Atomize(cx, "next", 4, 0));
    zero = INT_TO_JSVAL(0);
    if (!OBJ_DEFINE_PROPERTY(cx, it, arrId, thisv, NULL, NULL, 0, NULL) ||
        !OBJ_DEFINE_PROPERTY(cx, it, iId, zero, NULL, NULL, 0, NULL))
        return JS_FALSE;
    if (!JS_DefineFunction(cx, it, "next", iterator_next, 0, 0))
        return JS_FALSE;
    *rval = OBJECT_TO_JSVAL(it);
    return JS_TRUE;
}

static JSBool
install_on_proto(JSContext *cx, JSObject *global, const char *ctorName,
                 const char *key, JSNative fn)
{
    jsval cv, pv, fv;
    JSObject *ctor, *proto;
    JSFunction *f;
    jsid keyId;

    if (!JS_GetProperty(cx, global, ctorName, &cv) || !JSVAL_IS_OBJECT(cv))
        return JS_FALSE;
    ctor = JSVAL_TO_OBJECT(cv);
    if (!JS_GetProperty(cx, ctor, "prototype", &pv) || !JSVAL_IS_OBJECT(pv))
        return JS_FALSE;
    proto = JSVAL_TO_OBJECT(pv);
    f = JS_DefineFunction(cx, proto, key, fn, 0, 0);
    if (!f)
        return JS_FALSE;
    /* also define under the well-known "@@iterator" string key */
    keyId = ATOM_TO_JSID(js_Atomize(cx, "@@iterator", 10, 0));
    fv = OBJECT_TO_JSVAL(JS_GetFunctionObject(f));
    return OBJ_DEFINE_PROPERTY(cx, proto, keyId, fv, NULL, NULL, 0, NULL);
}

/* Create a Symbol object with the given description.  Exported (declared
   extern in jsobj.c) so Object.getOwnPropertySymbols can rebuild symbols for
   symbol-keyed own properties, which stringify to "Symbol(<desc>)". */
JSBool
js_NewSymbolWithDesc(JSContext *cx, const jschar *chars, uintN len,
                     jsval *rval)
{
    JSString *ds;

    ds = js_NewStringCopyN(cx, chars, len, 0);
    if (!ds)
        return JS_FALSE;
    return symbol_create(cx, STRING_TO_JSVAL(ds), rval);
}

/* Define Symbol.<name> = "@@<name>" on the Symbol constructor.  Well-known
   symbols are the "@@name" strings so that obj[Symbol.name] resolves through
   the ordinary string property key "@@name". */
static JSBool
define_well_known(JSContext *cx, JSObject *symFn, const char *name)
{
    char buf[32];
    jsid nameId;
    jsval v;
    size_t len;

    len = strlen(name);
    if (len + 3 > sizeof buf)
        return JS_FALSE;
    buf[0] = '@';
    buf[1] = '@';
    memcpy(buf + 2, name, len + 1);
    nameId = ATOM_TO_JSID(js_Atomize(cx, name, (uintN)len, 0));
    v = STRING_TO_JSVAL(ATOM_TO_STRING(js_Atomize(cx, buf, (uintN)(len + 2), 0)));
    return OBJ_DEFINE_PROPERTY(cx, symFn, nameId, v, NULL, NULL,
                               JSPROP_PERMANENT, NULL);
}

/* RetroZilla (ES2015): new.target, compiled by the parser as a call of this
   hidden global native.  The caller frame's callee is the constructor when
   the caller was invoked with 'new', and undefined otherwise. */
static JSBool
rz_new_target(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
              jsval *rval)
{
    JSStackFrame *fp, *caller;

    fp = cx->fp;
    caller = fp ? fp->down : NULL;
    if (caller && (caller->flags & JSFRAME_CONSTRUCTING) && caller->callee)
        *rval = OBJECT_TO_JSVAL(caller->callee);
    else
        *rval = JSVAL_VOID;
    return JS_TRUE;
}

JSBool
js_InitSymbolClass(JSContext *cx, JSObject *obj)
{
    JSFunction *symFn;
    jsval itv;
    jsid itId;

    /* Global Symbol function with for/keyFor, and Symbol.iterator. */
    symFn = JS_DefineFunction(cx, obj, "Symbol", js_SymbolConstructor, 1, 0);
    if (!symFn)
        return JS_FALSE;
    if (!JS_DefineFunction(cx, JS_GetFunctionObject(symFn), "for",
                           symbol_for, 1, 0))
        return JS_FALSE;
    if (!JS_DefineFunction(cx, JS_GetFunctionObject(symFn), "keyFor",
                           symbol_keyFor, 1, 0))
        return JS_FALSE;
    /* Symbol.iterator is the well-known string key used by for..of. */
    itId = ATOM_TO_JSID(js_Atomize(cx, "iterator", 8, 0));
    itv = STRING_TO_JSVAL(ATOM_TO_STRING(js_Atomize(cx, "@@iterator", 10, 0)));
    if (!OBJ_DEFINE_PROPERTY(cx, JS_GetFunctionObject(symFn), itId, itv,
                             NULL, NULL, JSPROP_PERMANENT, NULL))
        return JS_FALSE;
    /* RetroZilla (ES2015-ES2019): the remaining well-known symbols. */
    if (!define_well_known(cx, JS_GetFunctionObject(symFn), "toStringTag") ||
        !define_well_known(cx, JS_GetFunctionObject(symFn), "toPrimitive") ||
        !define_well_known(cx, JS_GetFunctionObject(symFn), "hasInstance") ||
        !define_well_known(cx, JS_GetFunctionObject(symFn), "species") ||
        !define_well_known(cx, JS_GetFunctionObject(symFn),
                           "isConcatSpreadable") ||
        !define_well_known(cx, JS_GetFunctionObject(symFn), "match") ||
        !define_well_known(cx, JS_GetFunctionObject(symFn), "replace") ||
        !define_well_known(cx, JS_GetFunctionObject(symFn), "search") ||
        !define_well_known(cx, JS_GetFunctionObject(symFn), "split") ||
        !define_well_known(cx, JS_GetFunctionObject(symFn), "asyncIterator"))
        return JS_FALSE;
    /* Hidden native backing the new.target meta-property. */
    if (!JS_DefineFunction(cx, obj, "__rzNewTarget", rz_new_target, 0, 0))
        return JS_FALSE;

    /* @@iterator on Array.prototype and String.prototype. */
    if (!install_on_proto(cx, obj, "Array", "@@iterator", iterable_iterator))
        return JS_FALSE;
    if (!install_on_proto(cx, obj, "String", "@@iterator", iterable_iterator))
        return JS_FALSE;
    return JS_TRUE;
}
