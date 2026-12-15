/* RetroZilla (card 043): ES6-style Map and Set collections.
   Strict C89: all declarations at the top of a block, no // comments. */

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
#include "jsarray.h"
#include "jsgc.h"
#include "jsdhash.h"
#include "jsnum.h"
#include "jsmap.h"

/* jsgc.c (card 194): drains the GC's delayed-children stack. */
extern void ScanDelayedChildren(JSContext *cx);

static JSClass js_MapClass = {
    "Map",
    JSCLASS_HAS_PRIVATE | JSCLASS_HAS_RESERVED_SLOTS(1),
    JS_PropertyStub,   /* addProperty */
    JS_PropertyStub,   /* delProperty */
    JS_PropertyStub,   /* getProperty */
    JS_PropertyStub,   /* setProperty */
    JS_EnumerateStub,
    JS_ResolveStub,
    JS_ConvertStub,
    JS_FinalizeStub
};

static JSClass js_SetClass = {
    "Set",
    JSCLASS_HAS_PRIVATE | JSCLASS_HAS_RESERVED_SLOTS(1),
    JS_PropertyStub,
    JS_PropertyStub,
    JS_PropertyStub,
    JS_PropertyStub,
    JS_EnumerateStub,
    JS_ResolveStub,
    JS_ConvertStub,
    JS_FinalizeStub
};

/* SameValueZero equality for keys. */
static JSBool
same_value_zero(jsval a, jsval b)
{
    if (JSVAL_IS_NUMBER(a) && JSVAL_IS_NUMBER(b)) {
        jsdouble x, y;
        if (JSVAL_IS_INT(a))
            x = (jsdouble)JSVAL_TO_INT(a);
        else
            x = *JSVAL_TO_DOUBLE(a);
        if (JSVAL_IS_INT(b))
            y = (jsdouble)JSVAL_TO_INT(b);
        else
            y = *JSVAL_TO_DOUBLE(b);
        if (x != x && y != y)
            return JS_TRUE;     /* NaN equals NaN */
        return x == y;          /* +0 equals -0 */
    }
    if (JSVAL_IS_STRING(a) && JSVAL_IS_STRING(b)) {
        JSString *sa = JSVAL_TO_STRING(a);
        JSString *sb = JSVAL_TO_STRING(b);
        jsuint la = JS_GetStringLength(sa);
        if (la != JS_GetStringLength(sb))
            return JS_FALSE;
        return memcmp(JS_GetStringChars(sa), JS_GetStringChars(sb),
                      la * sizeof(jschar)) == 0;
    }
    if (JSVAL_IS_OBJECT(a) || JSVAL_IS_OBJECT(b))
        return JSVAL_IS_OBJECT(a) && JSVAL_IS_OBJECT(b) &&
               JSVAL_TO_OBJECT(a) == JSVAL_TO_OBJECT(b);
    return a == b;              /* ints, booleans, null, undefined */
}

/* ---- RetroZilla (card 194): hash index over the backing array ----
   Map/Set keep ES6 insertion order in the backing JSArray (reserved slot 0,
   traced by the GC); a per-collection JSDHashTable maps key -> array slot
   (+1) so set/get/has/delete are O(1) average instead of O(N) scans. */

typedef struct MapIndexEntry {
    JSDHashEntryHdr hdr;        /* must be first */
    const void      *key;       /* jsval key (JSDHashEntryStub layout) */
    void            *value;     /* (void *)(uint32)(slot + 1) */
} MapIndexEntry;

JS_STATIC_DLL_CALLBACK(JSDHashNumber)
hash_jsval_key(JSDHashTable *table, const void *key)
{
    jsval v = (jsval) key;

    if (JSVAL_IS_INT(v))
        return (JSDHashNumber) JSVAL_TO_INT(v);
    if (JSVAL_IS_DOUBLE(v)) {
        jsdouble d = *JSVAL_TO_DOUBLE(v);
        if (d != d)
            return 0x7fffffff;      /* all NaN bit patterns hash alike */
        if (d == 0)
            d = 0;                  /* +0 equals -0 */
        return (JSDHashNumber) (JSDOUBLE_HI32(d) ^ JSDOUBLE_LO32(d));
    }
    if (JSVAL_IS_STRING(v))
        return js_HashString(JSVAL_TO_STRING(v));
    if (JSVAL_IS_OBJECT(v))
        return JS_PTR_TO_UINT32(JSVAL_TO_OBJECT(v));
    return (JSDHashNumber) v;       /* booleans, null, undefined */
}

JS_STATIC_DLL_CALLBACK(JSBool)
match_jsval_entry(JSDHashTable *table, const JSDHashEntryHdr *entry,
                  const void *key)
{
    const MapIndexEntry *e = (const MapIndexEntry *) entry;
    return same_value_zero((jsval) key, (jsval) e->key);
}

static const JSDHashTableOps MapIndexOps = {
    JS_DHashAllocTable,
    JS_DHashFreeTable,
    JS_DHashGetKeyStub,
    hash_jsval_key,
    match_jsval_entry,
    JS_DHashMoveEntryStub,
    JS_DHashClearEntryStub,
    JS_DHashFinalizeStub,
    NULL
};

/* The hash index lives in the collection object's private slot. */
static JSDHashTable *
map_index(JSContext *cx, JSObject *obj)
{
    return (JSDHashTable *) JS_GetPrivate(cx, obj);
}

static JSBool
map_index_init(JSContext *cx, JSObject *obj)
{
    JSDHashTable *t;

    t = (JSDHashTable *) JS_malloc(cx, sizeof(JSDHashTable));
    if (!t)
        return JS_FALSE;
    if (!JS_DHashTableInit(t, &MapIndexOps, NULL, sizeof(MapIndexEntry), 8)) {
        JS_free(cx, t);
        return JS_FALSE;
    }
    JS_SetPrivate(cx, obj, t);
    return JS_TRUE;
}

static void
map_index_finalize(JSContext *cx, JSObject *obj)
{
    JSDHashTable *t = (JSDHashTable *) JS_GetPrivate(cx, obj);
    if (t) {
        JS_DHashTableFinish(t);
        JS_free(cx, t);
        JS_SetPrivate(cx, obj, NULL);
    }
}

/* Find the array slot holding key, or -1 if absent. */
static jsint
map_index_lookup(JSContext *cx, JSObject *obj, jsval key)
{
    JSDHashTable *t = map_index(cx, obj);
    JSDHashEntryHdr *e;

    if (!t)
        return -1;
    e = JS_DHashTableOperate(t, (const void *) key, JS_DHASH_LOOKUP);
    if (!e || JS_DHASH_ENTRY_IS_FREE(e))
        return -1;
    return (jsint) (size_t) ((MapIndexEntry *) e)->value - 1;
}

static JSBool
map_index_add(JSContext *cx, JSObject *obj, jsval key, jsint slot)
{
    JSDHashTable *t = map_index(cx, obj);
    MapIndexEntry *e;

    if (!t)
        return JS_FALSE;
    e = (MapIndexEntry *) JS_DHashTableOperate(t, (const void *) key,
                                               JS_DHASH_ADD);
    if (!e)
        return JS_FALSE;
    e->key = (const void *) key;
    e->value = (void *) (size_t) (slot + 1);
    return JS_TRUE;
}

/* Reset the index to empty (after clear). */
static JSBool
map_index_reset(JSContext *cx, JSObject *obj)
{
    JSDHashTable *t = map_index(cx, obj);

    if (!t)
        return map_index_init(cx, obj);
    JS_DHashTableFinish(t);
    return JS_DHashTableInit(t, &MapIndexOps, NULL, sizeof(MapIndexEntry), 8);
}

/* Rebuild the whole index from the backing array (after deletes). */
static JSBool
map_index_rebuild(JSContext *cx, JSObject *obj, JSObject *arr, JSBool pair)
{
    JSDHashTable *t = map_index(cx, obj);
    jsuint len, i, step;
    jsval k;

    if (!t)
        return JS_FALSE;
    if (!map_index_reset(cx, obj))
        return JS_FALSE;
    t = map_index(cx, obj);
    if (!t)
        return JS_FALSE;
    if (!js_GetLengthProperty(cx, arr, &len))
        return JS_FALSE;
    step = pair ? 2 : 1;
    for (i = 0; i < len; i += step) {
        if (!OBJ_GET_PROPERTY(cx, arr, INT_TO_JSID((jsint) i), &k))
            return JS_FALSE;
        if (!map_index_add(cx, obj, k, (jsint) i))
            return JS_FALSE;
    }
    return JS_TRUE;
}

/* Fetch the backing array of a Map/Set object, or NULL with an error. */
static JSObject *
get_store(JSContext *cx, JSObject *obj)
{
    jsval av;
    if (!JS_GetReservedSlot(cx, obj, 0, &av) || !JSVAL_IS_OBJECT(av)) {
        JS_ReportError(cx, "Map/Set method called on incompatible receiver");
        return NULL;
    }
    return JSVAL_TO_OBJECT(av);
}

/* Core Map set: returns JS_TRUE and stores into *rval (the map) on success.
   RetroZilla (card 194): O(1) average via the hash index. */
static JSBool
map_set(JSContext *cx, JSObject *obj, jsval key, jsval val)
{
    JSObject *arr;
    jsuint len;
    jsint slot;

    arr = get_store(cx, obj);
    if (!arr)
        return JS_FALSE;
    slot = map_index_lookup(cx, obj, key);
    if (slot >= 0)
        return OBJ_SET_PROPERTY(cx, arr, INT_TO_JSID(slot + 1), &val);
    if (!js_GetLengthProperty(cx, arr, &len))
        return JS_FALSE;
    if (!OBJ_SET_PROPERTY(cx, arr, INT_TO_JSID((jsint) len), &key))
        return JS_FALSE;
    if (!OBJ_SET_PROPERTY(cx, arr, INT_TO_JSID((jsint) (len + 1)), &val))
        return JS_FALSE;
    return map_index_add(cx, obj, key, (jsint) len);
}

static JSBool
map_set_native(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
               jsval *rval)
{
    if (!map_set(cx, obj, argc > 0 ? argv[0] : JSVAL_VOID,
                 argc > 1 ? argv[1] : JSVAL_VOID))
        return JS_FALSE;
    *rval = OBJECT_TO_JSVAL(obj);
    return JS_TRUE;
}

static JSBool
map_get_native(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
               jsval *rval)
{
    JSObject *arr;
    jsint slot;

    arr = get_store(cx, obj);
    if (!arr)
        return JS_FALSE;
    slot = map_index_lookup(cx, obj, argc > 0 ? argv[0] : JSVAL_VOID);
    if (slot < 0) {
        *rval = JSVAL_VOID;
        return JS_TRUE;
    }
    return OBJ_GET_PROPERTY(cx, arr, INT_TO_JSID(slot + 1), rval);
}

static JSBool
map_has_native(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
               jsval *rval)
{
    if (!get_store(cx, obj))
        return JS_FALSE;
    *rval = map_index_lookup(cx, obj, argc > 0 ? argv[0] : JSVAL_VOID) >= 0
            ? JSVAL_TRUE : JSVAL_FALSE;
    return JS_TRUE;
}

static JSBool
map_delete_native(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                  jsval *rval)
{
    JSObject *arr;
    jsuint len;
    jsint slot, j;
    jsval v;

    arr = get_store(cx, obj);
    if (!arr)
        return JS_FALSE;
    slot = map_index_lookup(cx, obj, argc > 0 ? argv[0] : JSVAL_VOID);
    if (slot < 0) {
        *rval = JSVAL_FALSE;
        return JS_TRUE;
    }
    if (!js_GetLengthProperty(cx, arr, &len))
        return JS_FALSE;
    /* shift remaining entries down, preserving insertion order */
    for (j = slot; (jsuint)(j + 2) < len; j++) {
        if (!OBJ_GET_PROPERTY(cx, arr, INT_TO_JSID(j + 2), &v))
            return JS_FALSE;
        if (!OBJ_SET_PROPERTY(cx, arr, INT_TO_JSID(j), &v))
            return JS_FALSE;
    }
    if (!JS_SetArrayLength(cx, arr, len - 2))
        return JS_FALSE;
    /* card 194: indices shifted, so rebuild the hash index */
    if (!map_index_rebuild(cx, obj, arr, JS_TRUE))
        return JS_FALSE;
    *rval = JSVAL_TRUE;
    return JS_TRUE;
}

static JSBool
map_clear_native(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                 jsval *rval)
{
    JSObject *arr;
    arr = get_store(cx, obj);
    if (!arr)
        return JS_FALSE;
    if (!JS_SetArrayLength(cx, arr, 0))
        return JS_FALSE;
    if (!map_index_reset(cx, obj))
        return JS_FALSE;
    *rval = JSVAL_VOID;
    return JS_TRUE;
}

static JSBool
map_size_getter(JSContext *cx, JSObject *obj, jsval id, jsval *vp)
{
    jsval *rval = vp;
    JSObject *arr;
    jsuint len;
    arr = get_store(cx, obj);
    if (!arr)
        return JS_FALSE;
    if (!js_GetLengthProperty(cx, arr, &len))
        return JS_FALSE;
    *rval = INT_TO_JSVAL((jsint)(len / 2));
    return JS_TRUE;
}

static JSBool
set_size_getter(JSContext *cx, JSObject *obj, jsval id, jsval *vp)
{
    jsval *rval = vp;
    JSObject *arr;
    jsuint len;
    arr = get_store(cx, obj);
    if (!arr)
        return JS_FALSE;
    if (!js_GetLengthProperty(cx, arr, &len))
        return JS_FALSE;
    *rval = INT_TO_JSVAL((jsint)len);
    return JS_TRUE;
}

static JSBool
map_forEach_native(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                   jsval *rval)
{
    JSObject *arr, *thisObj;
    jsval av, cb, thisv, k, v, args[3], r;
    jsuint len, i;

    arr = get_store(cx, obj);
    if (!arr)
        return JS_FALSE;
    cb = argc > 0 ? argv[0] : JSVAL_VOID;
    thisv = argc > 1 ? argv[1] : OBJECT_TO_JSVAL(obj);
    if (!JS_ValueToObject(cx, thisv, &thisObj))
        return JS_FALSE;
    if (!js_GetLengthProperty(cx, arr, &len))
        return JS_FALSE;
    for (i = 0; i < len; i += 2) {
        if (!OBJ_GET_PROPERTY(cx, arr, INT_TO_JSID((jsint)i), &k))
            return JS_FALSE;
        if (!OBJ_GET_PROPERTY(cx, arr, INT_TO_JSID((jsint)(i + 1)), &v))
            return JS_FALSE;
        args[0] = v;
        args[1] = k;
        args[2] = OBJECT_TO_JSVAL(obj);
        if (!JS_CallFunctionValue(cx, thisObj, cb, 3, args, &r))
            return JS_FALSE;
    }
    *rval = JSVAL_VOID;
    return JS_TRUE;
}

static JSBool
set_forEach_native(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                   jsval *rval)
{
    JSObject *arr, *thisObj;
    jsval cb, thisv, v, args[3], r;
    jsuint len, i;

    arr = get_store(cx, obj);
    if (!arr)
        return JS_FALSE;
    cb = argc > 0 ? argv[0] : JSVAL_VOID;
    thisv = argc > 1 ? argv[1] : OBJECT_TO_JSVAL(obj);
    if (!JS_ValueToObject(cx, thisv, &thisObj))
        return JS_FALSE;
    if (!js_GetLengthProperty(cx, arr, &len))
        return JS_FALSE;
    for (i = 0; i < len; i++) {
        if (!OBJ_GET_PROPERTY(cx, arr, INT_TO_JSID((jsint)i), &v))
            return JS_FALSE;
        args[0] = v;
        args[1] = v;
        args[2] = OBJECT_TO_JSVAL(obj);
        if (!JS_CallFunctionValue(cx, thisObj, cb, 3, args, &r))
            return JS_FALSE;
    }
    *rval = JSVAL_VOID;
    return JS_TRUE;
}

/* ---- iterators (kind: 0=entries, 1=keys, 2=values; pair: Map stores pairs) ---- */

static JSBool
coll_iter_next(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
               jsval *rval)
{
    jsval sv, iv, kv, pv;
    JSObject *arr, *res, *pairArr;
    jsid sId, iId, kId, pId, doneId, valueId;
    jsuint i, len, step;
    jsint kind;
    JSBool pair, ok;
    jsval donev, valuev, k, v;

    sId = ATOM_TO_JSID(js_Atomize(cx, "$store", 6, 0));
    iId = ATOM_TO_JSID(js_Atomize(cx, "$i", 2, 0));
    kId = ATOM_TO_JSID(js_Atomize(cx, "$kind", 5, 0));
    pId = ATOM_TO_JSID(js_Atomize(cx, "$pair", 5, 0));
    doneId = ATOM_TO_JSID(js_Atomize(cx, "done", 4, 0));
    valueId = ATOM_TO_JSID(js_Atomize(cx, "value", 5, 0));

    if (!OBJ_GET_PROPERTY(cx, obj, sId, &sv) ||
        !OBJ_GET_PROPERTY(cx, obj, iId, &iv) ||
        !OBJ_GET_PROPERTY(cx, obj, kId, &kv) ||
        !OBJ_GET_PROPERTY(cx, obj, pId, &pv))
        return JS_FALSE;
    arr = JSVAL_TO_OBJECT(sv);
    i = (jsuint)JSVAL_TO_INT(iv);
    kind = JSVAL_TO_INT(kv);
    pair = JSVAL_TO_BOOLEAN(pv);
    step = pair ? 2 : 1;

    if (!js_GetLengthProperty(cx, arr, &len))
        return JS_FALSE;

    if (!JS_EnterLocalRootScope(cx))
        return JS_FALSE;
    *rval = JSVAL_VOID;
    res = js_NewObject(cx, &js_ObjectClass, NULL, NULL);
    if (!res) {
        JS_LeaveLocalRootScope(cx);
        return JS_FALSE;
    }
    if (i * step >= len) {
        donev = JSVAL_TRUE;
        valuev = JSVAL_VOID;
    } else {
        donev = JSVAL_FALSE;
        if (pair) {
            if (!OBJ_GET_PROPERTY(cx, arr, INT_TO_JSID((jsint)(i * 2)), &k) ||
                !OBJ_GET_PROPERTY(cx, arr, INT_TO_JSID((jsint)(i * 2 + 1)), &v)) {
                JS_LeaveLocalRootScope(cx);
                return JS_FALSE;
            }
            if (kind == 1) {
                valuev = k;
            } else if (kind == 2) {
                valuev = v;
            } else {
                pairArr = JS_NewArrayObject(cx, 0, NULL);
                if (!pairArr ||
                    !OBJ_SET_PROPERTY(cx, pairArr, INT_TO_JSID(0), &k) ||
                    !OBJ_SET_PROPERTY(cx, pairArr, INT_TO_JSID(1), &v)) {
                    JS_LeaveLocalRootScope(cx);
                    return JS_FALSE;
                }
                valuev = OBJECT_TO_JSVAL(pairArr);
            }
        } else {
            if (!OBJ_GET_PROPERTY(cx, arr, INT_TO_JSID((jsint)i), &v)) {
                JS_LeaveLocalRootScope(cx);
                return JS_FALSE;
            }
            valuev = v;
        }
        iv = INT_TO_JSVAL((jsint)(i + 1));
        if (!OBJ_SET_PROPERTY(cx, obj, iId, &iv)) {
            JS_LeaveLocalRootScope(cx);
            return JS_FALSE;
        }
    }
    ok = OBJ_DEFINE_PROPERTY(cx, res, doneId, donev, NULL, NULL, 0, NULL) &&
         OBJ_DEFINE_PROPERTY(cx, res, valueId, valuev, NULL, NULL, 0, NULL);
    if (ok)
        *rval = OBJECT_TO_JSVAL(res);
    JS_LeaveLocalRootScopeWithResult(cx, *rval);
    return ok;
}

static JSBool
make_iterator(JSContext *cx, JSObject *coll, jsint kind, JSBool pair,
              jsval *rval)
{
    JSObject *arr, *it;
    jsval sv, iv, kv, pv, thisv;
    jsid sId, iId, kId, pId, nextId;

    arr = get_store(cx, coll);
    if (!arr)
        return JS_FALSE;
    it = js_NewObject(cx, &js_ObjectClass, NULL, NULL);
    if (!it)
        return JS_FALSE;
    sId = ATOM_TO_JSID(js_Atomize(cx, "$store", 6, 0));
    iId = ATOM_TO_JSID(js_Atomize(cx, "$i", 2, 0));
    kId = ATOM_TO_JSID(js_Atomize(cx, "$kind", 5, 0));
    pId = ATOM_TO_JSID(js_Atomize(cx, "$pair", 5, 0));
    nextId = ATOM_TO_JSID(js_Atomize(cx, "next", 4, 0));
    sv = OBJECT_TO_JSVAL(arr);
    iv = INT_TO_JSVAL(0);
    kv = INT_TO_JSVAL(kind);
    pv = pair ? JSVAL_TRUE : JSVAL_FALSE;
    thisv = OBJECT_TO_JSVAL(coll);
    if (!OBJ_DEFINE_PROPERTY(cx, it, sId, sv, NULL, NULL, 0, NULL) ||
        !OBJ_DEFINE_PROPERTY(cx, it, iId, iv, NULL, NULL, 0, NULL) ||
        !OBJ_DEFINE_PROPERTY(cx, it, kId, kv, NULL, NULL, 0, NULL) ||
        !OBJ_DEFINE_PROPERTY(cx, it, pId, pv, NULL, NULL, 0, NULL))
        return JS_FALSE;
    if (!JS_DefineFunction(cx, it, "next", coll_iter_next, 0, 0))
        return JS_FALSE;
    *rval = OBJECT_TO_JSVAL(it);
    return JS_TRUE;
}

static JSBool
map_entries_native(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                   jsval *rval)
{
    return make_iterator(cx, obj, 0, JS_TRUE, rval);
}

static JSBool
map_keys_native(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                jsval *rval)
{
    return make_iterator(cx, obj, 1, JS_TRUE, rval);
}

static JSBool
map_values_native(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                  jsval *rval)
{
    return make_iterator(cx, obj, 2, JS_TRUE, rval);
}

/* Set methods */
static JSBool
set_add_native(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
               jsval *rval)
{
    JSObject *arr;
    jsval v;
    jsuint len;

    arr = get_store(cx, obj);
    if (!arr)
        return JS_FALSE;
    v = argc > 0 ? argv[0] : JSVAL_VOID;
    if (map_index_lookup(cx, obj, v) >= 0) {
        *rval = OBJECT_TO_JSVAL(obj);
        return JS_TRUE;
    }
    if (!js_GetLengthProperty(cx, arr, &len))
        return JS_FALSE;
    if (!OBJ_SET_PROPERTY(cx, arr, INT_TO_JSID((jsint) len), &v))
        return JS_FALSE;
    if (!map_index_add(cx, obj, v, (jsint) len))
        return JS_FALSE;
    *rval = OBJECT_TO_JSVAL(obj);
    return JS_TRUE;
}

static JSBool
set_has_native(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
               jsval *rval)
{
    if (!get_store(cx, obj))
        return JS_FALSE;
    *rval = map_index_lookup(cx, obj, argc > 0 ? argv[0] : JSVAL_VOID) >= 0
            ? JSVAL_TRUE : JSVAL_FALSE;
    return JS_TRUE;
}

static JSBool
set_delete_native(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                  jsval *rval)
{
    JSObject *arr;
    jsval v, e;
    jsuint len;
    jsint slot, j;

    arr = get_store(cx, obj);
    if (!arr)
        return JS_FALSE;
    v = argc > 0 ? argv[0] : JSVAL_VOID;
    slot = map_index_lookup(cx, obj, v);
    if (slot < 0) {
        *rval = JSVAL_FALSE;
        return JS_TRUE;
    }
    if (!js_GetLengthProperty(cx, arr, &len))
        return JS_FALSE;
    for (j = slot; (jsuint)(j + 1) < len; j++) {
        if (!OBJ_GET_PROPERTY(cx, arr, INT_TO_JSID(j + 1), &e))
            return JS_FALSE;
        if (!OBJ_SET_PROPERTY(cx, arr, INT_TO_JSID(j), &e))
            return JS_FALSE;
    }
    if (!JS_SetArrayLength(cx, arr, len - 1))
        return JS_FALSE;
    /* card 194: indices shifted, so rebuild the hash index */
    if (!map_index_rebuild(cx, obj, arr, JS_FALSE))
        return JS_FALSE;
    *rval = JSVAL_TRUE;
    return JS_TRUE;
}

static JSBool
set_clear_native(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                 jsval *rval)
{
    JSObject *arr;
    arr = get_store(cx, obj);
    if (!arr)
        return JS_FALSE;
    if (!JS_SetArrayLength(cx, arr, 0))
        return JS_FALSE;
    if (!map_index_reset(cx, obj))
        return JS_FALSE;
    *rval = JSVAL_VOID;
    return JS_TRUE;
}

static JSBool
set_values_native(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                  jsval *rval)
{
    return make_iterator(cx, obj, 2, JS_FALSE, rval);
}

/* ---- constructors ---- */

static JSObject *
new_collection(JSContext *cx, JSClass *clasp, JSObject *obj)
{
    JSObject *m, *proto, *arr;
    jsval pv;

    if (OBJ_GET_CLASS(cx, obj) == clasp)
        return obj;
    proto = NULL;
    if (cx->fp && cx->fp->fun) {
        JSObject *fo = JS_GetFunctionObject(cx->fp->fun);
        if (fo && JS_GetProperty(cx, fo, "prototype", &pv) &&
            JSVAL_IS_OBJECT(pv))
            proto = JSVAL_TO_OBJECT(pv);
    }
    m = js_NewObject(cx, clasp, proto, NULL);
    if (!m)
        return NULL;
    {
        JSTempValueRooter tvr;
        JS_PUSH_TEMP_ROOT_OBJECT(cx, m, &tvr);
        arr = JS_NewArrayObject(cx, 0, NULL);
        if (!arr || !JS_SetReservedSlot(cx, m, 0, OBJECT_TO_JSVAL(arr))) {
            JS_POP_TEMP_ROOT(cx, &tvr);
            return NULL;
        }
        /* allocate the O(1) hash index in the private slot */
        if (!map_index_init(cx, m)) {
            JS_SetReservedSlot(cx, m, 0, JSVAL_VOID);
            JS_POP_TEMP_ROOT(cx, &tvr);
            return NULL;
        }
        JS_POP_TEMP_ROOT(cx, &tvr);
    }
    return m;
}

static JSBool
map_constructor(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                jsval *rval)
{
    JSObject *m, *src;
    jsuint len, i;
    jsval pair, k, v;

    m = new_collection(cx, &js_MapClass, obj);
    if (!m)
        return JS_FALSE;
    /* optional initial iterable: array-like of [key, value] pairs */
    if (argc > 0 && JSVAL_IS_OBJECT(argv[0])) {
        src = JSVAL_TO_OBJECT(argv[0]);
        if (!js_GetLengthProperty(cx, src, &len))
            return JS_FALSE;
        for (i = 0; i < len; i++) {
            if (!OBJ_GET_PROPERTY(cx, src, INT_TO_JSID((jsint)i), &pair))
                return JS_FALSE;
            if (!JSVAL_IS_OBJECT(pair))
                continue;
            if (!OBJ_GET_PROPERTY(cx, JSVAL_TO_OBJECT(pair), INT_TO_JSID(0), &k))
                return JS_FALSE;
            if (!OBJ_GET_PROPERTY(cx, JSVAL_TO_OBJECT(pair), INT_TO_JSID(1), &v))
                return JS_FALSE;
            if (!map_set(cx, m, k, v))
                return JS_FALSE;
        }
    }
    *rval = OBJECT_TO_JSVAL(m);
    return JS_TRUE;
}

static JSBool
set_constructor(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                jsval *rval)
{
    JSObject *m, *src, *arr;
    jsval sv, e;
    jsuint len, i;

    m = new_collection(cx, &js_SetClass, obj);
    if (!m)
        return JS_FALSE;
    if (argc > 0 && JSVAL_IS_OBJECT(argv[0])) {
        src = JSVAL_TO_OBJECT(argv[0]);
        if (!js_GetLengthProperty(cx, src, &len))
            return JS_FALSE;
        if (!JS_GetReservedSlot(cx, m, 0, &sv) || !JSVAL_IS_OBJECT(sv))
            return JS_FALSE;
        arr = JSVAL_TO_OBJECT(sv);
        for (i = 0; i < len; i++) {
            jsuint alen;
            if (!OBJ_GET_PROPERTY(cx, src, INT_TO_JSID((jsint)i), &e))
                return JS_FALSE;
            /* RetroZilla (card 108): Set(iterable) must dedup like Set.add;
               card 194: dedup via the O(1) hash index */
            if (map_index_lookup(cx, m, e) >= 0)
                continue;
            if (!js_GetLengthProperty(cx, arr, &alen))
                return JS_FALSE;
            if (!OBJ_SET_PROPERTY(cx, arr, INT_TO_JSID((jsint) alen), &e))
                return JS_FALSE;
            if (!map_index_add(cx, m, e, (jsint) alen))
                return JS_FALSE;
        }
    }
    *rval = OBJECT_TO_JSVAL(m);
    return JS_TRUE;
}

/* ---- RetroZilla (card 044): WeakMap / WeakSet with ephemeron-style GC ---- */

typedef struct WeakStore {
    JSObject        *owner;     /* owning WeakMap/WeakSet (card 194) */
    jsval           *keys;      /* not traced: weak by omission */
    jsval           *vals;      /* marked only when the key is marked */
    uint32          count;
    uint32          cap;
    JSDHashTable    hash;       /* card 194: key -> index+1 hash index */
    JSBool          hashInit;
    struct WeakStore *next;
} WeakStore;

static WeakStore *weakStoreList = NULL;

static JSClass js_WeakMapClass = {
    "WeakMap",
    JSCLASS_HAS_PRIVATE | JSCLASS_HAS_RESERVED_SLOTS(1),
    JS_PropertyStub,
    JS_PropertyStub,
    JS_PropertyStub,
    JS_PropertyStub,
    JS_EnumerateStub,
    JS_ResolveStub,
    JS_ConvertStub,
    NULL                /* finalize set below */
};

static JSClass js_WeakSetClass = {
    "WeakSet",
    JSCLASS_HAS_PRIVATE | JSCLASS_HAS_RESERVED_SLOTS(1),
    JS_PropertyStub,
    JS_PropertyStub,
    JS_PropertyStub,
    JS_PropertyStub,
    JS_EnumerateStub,
    JS_ResolveStub,
    JS_ConvertStub,
    NULL
};

static void
weak_store_finalize(JSContext *cx, JSObject *obj)
{
    WeakStore *ws, **pp;
    ws = (WeakStore *) JS_GetPrivate(cx, obj);
    if (!ws)
        return;
    JS_SetPrivate(cx, obj, NULL);
    for (pp = &weakStoreList; *pp; pp = &(*pp)->next) {
        if (*pp == ws) {
            *pp = ws->next;
            break;
        }
    }
    if (ws->hashInit)
        JS_DHashTableFinish(&ws->hash);
    if (ws->keys)
        JS_free(cx, ws->keys);
    if (ws->vals)
        JS_free(cx, ws->vals);
    JS_free(cx, ws);
}

static WeakStore *
weak_store_get(JSContext *cx, JSObject *obj)
{
    WeakStore *ws;
    ws = (WeakStore *) JS_GetPrivate(cx, obj);
    if (!ws) {
        JS_ReportError(cx, "WeakMap/WeakSet method called on incompatible receiver");
        return NULL;
    }
    return ws;
}

static JSBool
weak_store_ensure(JSContext *cx, WeakStore *ws)
{
    if (ws->count == ws->cap) {
        uint32 ncap = ws->cap ? ws->cap * 2 : 8;
        jsval *nk = (jsval *) JS_realloc(cx, ws->keys, ncap * sizeof(jsval));
        jsval *nv;
        if (!nk)
            return JS_FALSE;
        ws->keys = nk;
        nv = (jsval *) JS_realloc(cx, ws->vals, ncap * sizeof(jsval));
        if (!nv)
            return JS_FALSE;
        ws->vals = nv;
        ws->cap = ncap;
    }
    return JS_TRUE;
}

/* ---- card 194: O(1) average key lookup for WeakStore ---- */

static jsint
weak_find(WeakStore *ws, jsval key)
{
    uint32 i;
    jsint slot;

    if (ws->hashInit) {
        JSDHashEntryHdr *e = JS_DHashTableOperate(&ws->hash, (const void *) key,
                                                   JS_DHASH_LOOKUP);
        if (e && !JS_DHASH_ENTRY_IS_FREE(e)) {
            slot = (jsint) (size_t) ((MapIndexEntry *) e)->value - 1;
            return (slot >= 0 && (uint32) slot < ws->count) ? slot : -1;
        }
        return -1;
    }
    for (i = 0; i < ws->count; i++)
        if (ws->keys[i] == key)
            return (jsint) i;
    return -1;
}

static JSBool
weak_index_add(JSContext *cx, WeakStore *ws, jsval key, uint32 slot)
{
    MapIndexEntry *e;

    if (!ws->hashInit) {
        if (!JS_DHashTableInit(&ws->hash, &MapIndexOps, NULL,
                               sizeof(MapIndexEntry), 8))
            return JS_FALSE;
        ws->hashInit = JS_TRUE;
    }
    e = (MapIndexEntry *) JS_DHashTableOperate(&ws->hash, (const void *) key,
                                               JS_DHASH_ADD);
    if (!e)
        return JS_FALSE;
    e->key = (const void *) key;
    e->value = (void *) (size_t) (slot + 1);
    return JS_TRUE;
}

/* Rebuild the hash index after entries were removed or compacted.  On
   failure the store falls back to the linear scan in weak_find. */
static void
weak_index_rebuild(JSContext *cx, WeakStore *ws)
{
    JSDHashTable tmp;
    uint32 i;

    if (!JS_DHashTableInit(&tmp, &MapIndexOps, NULL, sizeof(MapIndexEntry), 8))
        goto fallback;
    for (i = 0; i < ws->count; i++) {
        MapIndexEntry *e = (MapIndexEntry *)
            JS_DHashTableOperate(&tmp, (const void *) ws->keys[i], JS_DHASH_ADD);
        if (!e) {
            JS_DHashTableFinish(&tmp);
            goto fallback;
        }
        e->key = (const void *) ws->keys[i];
        e->value = (void *) (size_t) (i + 1);
    }
    if (ws->hashInit)
        JS_DHashTableFinish(&ws->hash);
    ws->hash = tmp;
    ws->hashInit = JS_TRUE;
    return;

  fallback:
    if (ws->hashInit) {
        JS_DHashTableFinish(&ws->hash);
        ws->hashInit = JS_FALSE;
    }
}

/* Called from js_GC (jsgc.c) after the mark phase, before sweep:
   fixpoint-mark values of entries whose keys are marked, then drop
   entries whose keys are dead. */
void
js_WeakCollectionsGC(JSContext *cx)
{
    WeakStore *ws;
    int changed;

    /* RetroZilla (card 194): run the ephemeron fixpoint GLOBALLY across all
       live WeakStore instances until stable, so chained ephemerons
       (wm1.set(k1, k2); wm2.set(k2, v2)) keep v2 alive while k1 lives. */
    do {
        changed = 0;
        for (ws = weakStoreList; ws; ws = ws->next) {
            uint32 i;
            /* A dead owning collection must not retain values. */
            if (ws->owner) {
                uint8 *oflags = js_GetGCThingFlags(ws->owner);
                if (oflags && !(*oflags & GCF_MARK)) {
                    if (ws->count != 0)
                        changed = 1;
                    ws->count = 0;
                    continue;
                }
            }
            for (i = 0; i < ws->count; i++) {
                jsval k = ws->keys[i];
                jsval v = ws->vals[i];
                if (JSVAL_IS_OBJECT(k) && JSVAL_IS_GCTHING(v)) {
                    uint8 *kflags = js_GetGCThingFlags(JSVAL_TO_GCTHING(k));
                    if (kflags && (*kflags & GCF_MARK)) {
                        uint8 *vflags = js_GetGCThingFlags(JSVAL_TO_GCTHING(v));
                        if (vflags && !(*vflags & GCF_MARK)) {
                            js_MarkGCThing(cx, JSVAL_TO_GCTHING(v));
                            changed = 1;
                            /* Drain deep graphs reached from WeakMap values
                               now, so they are never prematurely swept or trip
                               JS_ASSERT(!a->prevUnscanned) (card 194). */
                            ScanDelayedChildren(cx);
                        }
                    }
                }
            }
        }
    } while (changed);

    /* Drop entries whose keys died. */
    for (ws = weakStoreList; ws; ws = ws->next) {
        uint32 i, n;
        n = 0;
        for (i = 0; i < ws->count; i++) {
            jsval k = ws->keys[i];
            if (JSVAL_IS_OBJECT(k)) {
                uint8 *kflags = js_GetGCThingFlags(JSVAL_TO_GCTHING(k));
                if (kflags && !(*kflags & GCF_MARK))
                    continue;       /* dead key: drop the entry */
            }
            ws->keys[n] = ws->keys[i];
            ws->vals[n] = ws->vals[i];
            n++;
        }
        if (n != ws->count) {
            ws->count = n;
            weak_index_rebuild(cx, ws);  /* card 194: keep hash indices valid */
        }
    }
}

static JSBool
weakmap_set_native(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                   jsval *rval)
{
    WeakStore *ws;
    jsval key, val;
    jsint slot;
    ws = weak_store_get(cx, obj);
    if (!ws)
        return JS_FALSE;
    key = argc > 0 ? argv[0] : JSVAL_VOID;
    val = argc > 1 ? argv[1] : JSVAL_VOID;
    if (JSVAL_IS_PRIMITIVE(key)) {
        JS_ReportErrorNumber(cx, js_GetErrorMessage, NULL,
                             JSMSG_CANT_CONVERT_TO, "WeakMap key", "object");
        return JS_FALSE;
    }
    slot = weak_find(ws, key);      /* card 194: O(1) average */
    if (slot >= 0) {
        ws->vals[slot] = val;
        *rval = OBJECT_TO_JSVAL(obj);
        return JS_TRUE;
    }
    if (!weak_store_ensure(cx, ws))
        return JS_FALSE;
    ws->keys[ws->count] = key;
    ws->vals[ws->count] = val;
    if (!weak_index_add(cx, ws, key, ws->count))
        return JS_FALSE;
    ws->count++;
    *rval = OBJECT_TO_JSVAL(obj);
    return JS_TRUE;
}

static JSBool
weakmap_get_native(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                   jsval *rval)
{
    WeakStore *ws;
    jsint slot;
    ws = weak_store_get(cx, obj);
    if (!ws)
        return JS_FALSE;
    if (argc > 0) {
        slot = weak_find(ws, argv[0]);  /* card 194: O(1) average */
        if (slot >= 0) {
            *rval = ws->vals[slot];
            return JS_TRUE;
        }
    }
    *rval = JSVAL_VOID;
    return JS_TRUE;
}

static JSBool
weakmap_has_native(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                   jsval *rval)
{
    WeakStore *ws;
    ws = weak_store_get(cx, obj);
    if (!ws)
        return JS_FALSE;
    if (argc > 0 && weak_find(ws, argv[0]) >= 0) {
        *rval = JSVAL_TRUE;
        return JS_TRUE;
    }
    *rval = JSVAL_FALSE;
    return JS_TRUE;
}

static JSBool
weakmap_delete_native(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                      jsval *rval)
{
    WeakStore *ws;
    uint32 j;
    jsint slot;
    ws = weak_store_get(cx, obj);
    if (!ws)
        return JS_FALSE;
    if (argc > 0) {
        slot = weak_find(ws, argv[0]);  /* card 194: O(1) average */
        if (slot >= 0) {
            for (j = (uint32) slot; j + 1 < ws->count; j++) {
                ws->keys[j] = ws->keys[j + 1];
                ws->vals[j] = ws->vals[j + 1];
            }
            ws->count--;
            weak_index_rebuild(cx, ws);  /* card 194: indices shifted */
            *rval = JSVAL_TRUE;
            return JS_TRUE;
        }
    }
    *rval = JSVAL_FALSE;
    return JS_TRUE;
}

static JSBool
weakset_add_native(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                   jsval *rval)
{
    WeakStore *ws;
    jsval key;
    ws = weak_store_get(cx, obj);
    if (!ws)
        return JS_FALSE;
    key = argc > 0 ? argv[0] : JSVAL_VOID;
    if (JSVAL_IS_PRIMITIVE(key)) {
        JS_ReportErrorNumber(cx, js_GetErrorMessage, NULL,
                             JSMSG_CANT_CONVERT_TO, "WeakSet value", "object");
        return JS_FALSE;
    }
    if (weak_find(ws, key) >= 0) {  /* card 194: O(1) average */
        *rval = OBJECT_TO_JSVAL(obj);
        return JS_TRUE;
    }
    if (!weak_store_ensure(cx, ws))
        return JS_FALSE;
    ws->keys[ws->count] = key;
    ws->vals[ws->count] = JSVAL_VOID;
    if (!weak_index_add(cx, ws, key, ws->count))
        return JS_FALSE;
    ws->count++;
    *rval = OBJECT_TO_JSVAL(obj);
    return JS_TRUE;
}

static JSBool
weakset_has_native(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                   jsval *rval)
{
    WeakStore *ws;
    ws = weak_store_get(cx, obj);
    if (!ws)
        return JS_FALSE;
    if (argc > 0 && weak_find(ws, argv[0]) >= 0) {
        *rval = JSVAL_TRUE;
        return JS_TRUE;
    }
    *rval = JSVAL_FALSE;
    return JS_TRUE;
}

static JSBool
weakset_delete_native(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                      jsval *rval)
{
    WeakStore *ws;
    uint32 j;
    jsint slot;
    ws = weak_store_get(cx, obj);
    if (!ws)
        return JS_FALSE;
    if (argc > 0) {
        slot = weak_find(ws, argv[0]);  /* card 194: O(1) average */
        if (slot >= 0) {
            for (j = (uint32) slot; j + 1 < ws->count; j++) {
                ws->keys[j] = ws->keys[j + 1];
                ws->vals[j] = ws->vals[j + 1];
            }
            ws->count--;
            weak_index_rebuild(cx, ws);  /* card 194: indices shifted */
            *rval = JSVAL_TRUE;
            return JS_TRUE;
        }
    }
    *rval = JSVAL_FALSE;
    return JS_TRUE;
}

static JSBool
weak_constructor(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                 jsval *rval, JSClass *clasp)
{
    JSObject *m, *proto;
    WeakStore *ws;
    jsval pv;
    if (OBJ_GET_CLASS(cx, obj) == clasp && JS_GetPrivate(cx, obj))
        m = obj;
    else {
        proto = NULL;
        if (cx->fp && cx->fp->fun) {
            JSObject *fo = JS_GetFunctionObject(cx->fp->fun);
            if (fo && JS_GetProperty(cx, fo, "prototype", &pv) &&
                JSVAL_IS_OBJECT(pv))
                proto = JSVAL_TO_OBJECT(pv);
        }
        m = js_NewObject(cx, clasp, proto, NULL);
        if (!m)
            return JS_FALSE;
    }
    if (!JS_GetPrivate(cx, m)) {
        ws = (WeakStore *) JS_malloc(cx, sizeof(WeakStore));
        if (!ws)
            return JS_FALSE;
        ws->owner = m;      /* card 194: back-pointer for GC liveness */
        ws->keys = NULL;
        ws->vals = NULL;
        ws->count = 0;
        ws->cap = 0;
        ws->hashInit = JS_FALSE;
        ws->next = weakStoreList;
        weakStoreList = ws;
        if (!JS_SetPrivate(cx, m, ws))
            return JS_FALSE;
    }
    *rval = OBJECT_TO_JSVAL(m);
    return JS_TRUE;
}

static JSBool
weakmap_constructor(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                    jsval *rval)
{
    return weak_constructor(cx, obj, argc, argv, rval, &js_WeakMapClass);
}

static JSBool
weakset_constructor(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                    jsval *rval)
{
    return weak_constructor(cx, obj, argc, argv, rval, &js_WeakSetClass);
}

/* ---- registration ---- */

JSBool
js_InitMapSetClass(JSContext *cx, JSObject *obj)
{
    JSFunction *mapFn, *setFn, *entriesFn, *weakFn;
    JSObject *mapProto, *setProto, *weakProto;
    jsval pv, fv;
    jsid itId, sizeId;

    js_MapClass.finalize = map_index_finalize;
    js_SetClass.finalize = map_index_finalize;
    js_WeakMapClass.finalize = weak_store_finalize;
    js_WeakSetClass.finalize = weak_store_finalize;

    mapFn = JS_DefineFunction(cx, obj, "Map", map_constructor, 0, 0);
    if (!mapFn)
        return JS_FALSE;
    setFn = JS_DefineFunction(cx, obj, "Set", set_constructor, 0, 0);
    if (!setFn)
        return JS_FALSE;
    weakFn = JS_DefineFunction(cx, obj, "WeakMap", weakmap_constructor, 0, 0);
    if (!weakFn)
        return JS_FALSE;
    if (!JS_DefineFunction(cx, obj, "WeakSet", weakset_constructor, 0, 0))
        return JS_FALSE;

    if (!JS_GetProperty(cx, JS_GetFunctionObject(mapFn), "prototype", &pv) ||
        !JSVAL_IS_OBJECT(pv))
        return JS_FALSE;
    mapProto = JSVAL_TO_OBJECT(pv);
    if (!JS_GetProperty(cx, JS_GetFunctionObject(setFn), "prototype", &pv) ||
        !JSVAL_IS_OBJECT(pv))
        return JS_FALSE;
    setProto = JSVAL_TO_OBJECT(pv);

    itId = ATOM_TO_JSID(js_Atomize(cx, "@@iterator", 10, 0));
    sizeId = ATOM_TO_JSID(js_Atomize(cx, "size", 4, 0));

    /* Map.prototype methods */
    if (!JS_DefineFunction(cx, mapProto, "set", map_set_native, 2, 0) ||
        !JS_DefineFunction(cx, mapProto, "get", map_get_native, 1, 0) ||
        !JS_DefineFunction(cx, mapProto, "has", map_has_native, 1, 0) ||
        !JS_DefineFunction(cx, mapProto, "delete", map_delete_native, 1, 0) ||
        !JS_DefineFunction(cx, mapProto, "clear", map_clear_native, 0, 0) ||
        !JS_DefineFunction(cx, mapProto, "forEach", map_forEach_native, 1, 0) ||
        !JS_DefineFunction(cx, mapProto, "keys", map_keys_native, 0, 0) ||
        !JS_DefineFunction(cx, mapProto, "values", map_values_native, 0, 0))
        return JS_FALSE;
    entriesFn = JS_DefineFunction(cx, mapProto, "entries", map_entries_native, 0, 0);
    if (!entriesFn)
        return JS_FALSE;
    /* Map.prototype["@@iterator"] === Map.prototype.entries */
    fv = OBJECT_TO_JSVAL(JS_GetFunctionObject(entriesFn));
    if (!OBJ_DEFINE_PROPERTY(cx, mapProto, itId, fv, NULL, NULL, 0, NULL))
        return JS_FALSE;
    /* Map.prototype.size accessor */
    if (!OBJ_DEFINE_PROPERTY(cx, mapProto, sizeId, JSVAL_VOID,
                             map_size_getter, NULL, 0, NULL))
        return JS_FALSE;

    /* Set.prototype methods */
    if (!JS_DefineFunction(cx, setProto, "add", set_add_native, 1, 0) ||
        !JS_DefineFunction(cx, setProto, "has", set_has_native, 1, 0) ||
        !JS_DefineFunction(cx, setProto, "delete", set_delete_native, 1, 0) ||
        !JS_DefineFunction(cx, setProto, "clear", set_clear_native, 0, 0) ||
        !JS_DefineFunction(cx, setProto, "forEach", set_forEach_native, 1, 0))
        return JS_FALSE;
    entriesFn = JS_DefineFunction(cx, setProto, "values", set_values_native, 0, 0);
    if (!entriesFn)
        return JS_FALSE;
    /* Set.prototype["@@iterator"] === Set.prototype.values */
    fv = OBJECT_TO_JSVAL(JS_GetFunctionObject(entriesFn));
    if (!OBJ_DEFINE_PROPERTY(cx, setProto, itId, fv, NULL, NULL, 0, NULL))
        return JS_FALSE;
    if (!OBJ_DEFINE_PROPERTY(cx, setProto, sizeId, JSVAL_VOID,
                             set_size_getter, NULL, 0, NULL))
        return JS_FALSE;

    /* WeakMap.prototype */
    if (!JS_GetProperty(cx, JS_GetFunctionObject(weakFn), "prototype", &pv) ||
        !JSVAL_IS_OBJECT(pv))
        return JS_FALSE;
    weakProto = JSVAL_TO_OBJECT(pv);
    if (!JS_DefineFunction(cx, weakProto, "set", weakmap_set_native, 2, 0) ||
        !JS_DefineFunction(cx, weakProto, "get", weakmap_get_native, 1, 0) ||
        !JS_DefineFunction(cx, weakProto, "has", weakmap_has_native, 1, 0) ||
        !JS_DefineFunction(cx, weakProto, "delete", weakmap_delete_native, 1, 0))
        return JS_FALSE;

    /* WeakSet.prototype */
    if (!JS_GetProperty(cx, obj, "WeakSet", &pv) || !JSVAL_IS_OBJECT(pv))
        return JS_FALSE;
    if (!JS_GetProperty(cx, JSVAL_TO_OBJECT(pv), "prototype", &fv) ||
        !JSVAL_IS_OBJECT(fv))
        return JS_FALSE;
    weakProto = JSVAL_TO_OBJECT(fv);
    if (!JS_DefineFunction(cx, weakProto, "add", weakset_add_native, 1, 0) ||
        !JS_DefineFunction(cx, weakProto, "has", weakset_has_native, 1, 0) ||
        !JS_DefineFunction(cx, weakProto, "delete", weakset_delete_native, 1, 0))
        return JS_FALSE;
    return JS_TRUE;
}
