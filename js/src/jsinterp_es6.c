/* -*- Mode: C; tab-width: 8; indent-tabs-mode: nil; c-basic-offset: 4 -*-
 * vim: set ts=8 sw=4 et tw=78:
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
 * The Original Code is Mozilla Communicator client code, released
 * March 31, 1998.
 *
 * The Initial Developer of the Original Code is
 * Netscape Communications Corporation.
 * Portions created by the Initial Developer are Copyright (C) 1998
 * the Initial Developer. All Rights Reserved.
 *
 * Contributor(s):
 *
 * Alternatively, the contents of this file may be used under the terms of
 * either of the GNU General Public License Version 2 or later (the "GPL"),
 * or the GNU Lesser General Public License Version 2.1 or later (the "LGPL"),
 * in which case the provisions of the GPL or the LGPL are applicable instead
 * of those above. If you wish to allow use of your version of this file only
 * under the terms of either the GPL or the LGPL, and not to allow others to
 * use your version of this file under the terms of the MPL, indicate your
 * decision by deleting the provisions above and replace them with the notice
 * and other provisions required by the GPL or the LGPL. If you do not delete
 * the provisions above, a recipient may use your version of this file under
 * the terms of any one of the MPL, the GPL or the LGPL.
 *
 * ***** END LICENSE BLOCK ***** */

/*
 * JavaScript bytecode interpreter.
 */
#include "jsstddef.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "jstypes.h"
#include "jsarena.h" /* Added by JSIFY */
#include "jsutil.h" /* Added by JSIFY */
#include "jsprf.h"
#include "jsapi.h"
#include "jsarray.h"
#include "jsatom.h"
#include "jsbool.h"
#include "jscntxt.h"
#include "jsconfig.h"
#include "jsdbgapi.h"
#include "jsfun.h"
#include "jsgc.h"
#include "jsinterp.h"
#include "jsiter.h"
#include "jslock.h"
#include "jsnum.h"
#include "jsobj.h"
#include "jsopcode.h"
#include "jsscan.h"
#include "jsscope.h"
#include "jsscript.h"
#include "jsstr.h"

#if JS_HAS_XML_SUPPORT
#include "jsxml.h"
#endif
/*
 * RetroZilla (card 194): cold ES6 interpreter slow paths extracted from
 * jsinterp.c into their own translation unit (jsinterp_es6.c), keeping the
 * js_Interpret dispatch switch compact in L1 I-cache.
 */

extern JSBool js_SpreadIntoArray(JSContext *cx, JSObject *target, jsval src);
extern JSBool js_SpreadIntoObject(JSContext *cx, JSObject *target, jsval src);
extern JSObject *js_CloneBlockObject(JSContext *cx, JSObject *proto,
                                     JSObject *parent, JSStackFrame *fp);
extern JSBool js_PutBlockObject(JSContext *cx, JSObject *obj);

/*
 * JSOP_CLONEBLOCK (card 197): per-iteration for-let bindings.  Clone the
 * innermost JSBlockObject on fp->blockChain, copying the current iteration
 * values into the clone's own slots (js_PutBlockObject), and make the clone
 * the active block.  Closures created later in this iteration capture the
 * clone, so each iteration gets a fresh binding.  No stack effect, so sp is
 * left alone (nuses == ndefs == 0 in jsopcode.tbl).
 */
JSBool
js_ES6OpCloneBlock(JSContext *cx, JSStackFrame *fp, jsbytecode *pc, jsval **spp)
{
    JSObject *blockObj, *clone;

    blockObj = fp->blockChain;
    if (blockObj && OBJ_GET_CLASS(cx, blockObj) == &js_BlockClass) {
        clone = js_CloneBlockObject(cx, blockObj,
                                    OBJ_GET_PARENT(cx, blockObj), fp);
        if (!clone)
            return JS_FALSE;
        if (!js_PutBlockObject(cx, clone))
            return JS_FALSE;
        fp->blockChain = clone;
    }
    return JS_TRUE;
}

/* JSOP_NULLISH (card 048): a ?? b -- keep b only when a is null/undefined. */
JSBool
js_ES6OpNullish(JSContext *cx, JSStackFrame *fp, jsbytecode *pc, jsval **spp)
{
    jsval *sp = *spp;
    jsint depth = (jsint) fp->script->depth;
    jsval rval, lval;

    rval = *--sp;
    lval = *--sp;
    sp[-depth] = (jsval) pc;
    *sp++ = (JSVAL_IS_NULL(lval) || JSVAL_IS_VOID(lval)) ? rval : lval;
    *spp = sp;
    return JS_TRUE;
}

/* JSOP_LORVAL (card 048): value form of || for logical assignment. */
JSBool
js_ES6OpLorval(JSContext *cx, JSStackFrame *fp, jsbytecode *pc, jsval **spp)
{
    jsval *sp = *spp;
    jsint depth = (jsint) fp->script->depth;
    JSBool ok, cond;
    jsval rval, lval;

    rval = sp[-1];
    lval = sp[-2];
    fp->sp = sp;
    fp->pc = pc;
    ok = js_ValueToBoolean(cx, lval, &cond);
    if (!ok)
        return JS_FALSE;
    sp -= 2;
    sp[-depth] = (jsval) pc;
    *sp++ = cond ? lval : rval;
    *spp = sp;
    return JS_TRUE;
}

/* JSOP_LANDVAL (card 048): value form of && for logical assignment. */
JSBool
js_ES6OpLandval(JSContext *cx, JSStackFrame *fp, jsbytecode *pc, jsval **spp)
{
    jsval *sp = *spp;
    jsint depth = (jsint) fp->script->depth;
    JSBool ok, cond;
    jsval rval, lval;

    rval = sp[-1];
    lval = sp[-2];
    fp->sp = sp;
    fp->pc = pc;
    ok = js_ValueToBoolean(cx, lval, &cond);
    if (!ok)
        return JS_FALSE;
    sp -= 2;
    sp[-depth] = (jsval) pc;
    *sp++ = cond ? rval : lval;
    *spp = sp;
    return JS_TRUE;
}

/* JSOP_SPREADINIT (cards 040/143): spread an iterable into array target. */
JSBool
js_ES6OpSpreadInit(JSContext *cx, JSStackFrame *fp, jsbytecode *pc, jsval **spp)
{
    jsval *sp = *spp;
    JSBool ok;
    jsval rval, lval;

    JS_ASSERT(sp - fp->spbase >= 2);
    rval = sp[-1];
    lval = sp[-2];
    JS_ASSERT(JSVAL_IS_OBJECT(lval));
    fp->sp = sp;
    fp->pc = pc;
    ok = js_SpreadIntoArray(cx, JSVAL_TO_OBJECT(lval), rval);
    if (!ok)
        return JS_FALSE;
    --sp;
    *spp = sp;
    return JS_TRUE;
}

/* JSOP_SPREADPROP (cards 040/143): spread properties into object target. */
JSBool
js_ES6OpSpreadProp(JSContext *cx, JSStackFrame *fp, jsbytecode *pc, jsval **spp)
{
    jsval *sp = *spp;
    JSBool ok;
    jsval rval, lval;

    JS_ASSERT(sp - fp->spbase >= 2);
    rval = sp[-1];
    lval = sp[-2];
    JS_ASSERT(JSVAL_IS_OBJECT(lval));
    fp->sp = sp;
    fp->pc = pc;
    ok = js_SpreadIntoObject(cx, JSVAL_TO_OBJECT(lval), rval);
    if (!ok)
        return JS_FALSE;
    --sp;
    *spp = sp;
    return JS_TRUE;
}

/* JSOP_APPENDINIT (cards 040/143): append one value to NEWINIT array. */
JSBool
js_ES6OpAppendInit(JSContext *cx, JSStackFrame *fp, jsbytecode *pc, jsval **spp)
{
    jsval *sp = *spp;
    JSBool ok;
    JSObject *obj;
    jsval rval, lval;
    jsuint alen;

    JS_ASSERT(sp - fp->spbase >= 2);
    rval = sp[-1];
    lval = sp[-2];
    JS_ASSERT(JSVAL_IS_OBJECT(lval));
    obj = JSVAL_TO_OBJECT(lval);
    fp->sp = sp;
    fp->pc = pc;
    ok = js_GetLengthProperty(cx, obj, &alen);
    if (!ok)
        return JS_FALSE;
    ok = OBJ_SET_PROPERTY(cx, obj, INT_TO_JSID((jsint) alen), &rval);
    if (!ok)
        return JS_FALSE;
    --sp;
    *spp = sp;
    return JS_TRUE;
}

/* JSOP_RESTARGS (cards 040/143): build array of args from slot to argc. */
JSBool
js_ES6OpRestArgs(JSContext *cx, JSStackFrame *fp, jsbytecode *pc, jsval **spp)
{
    jsval *sp = *spp;
    jsint depth = (jsint) fp->script->depth;
    jsuint rslot, ri, n;
    JSObject *arrobj;

    rslot = GET_UINT16(pc);
    n = (fp->argc > rslot) ? fp->argc - rslot : 0;
    fp->sp = sp;
    fp->pc = pc;
    arrobj = JS_NewArrayObject(cx, (jsint) n, NULL);
    if (!arrobj)
        return JS_FALSE;
    sp[-depth] = (jsval) pc;
    *sp++ = OBJECT_TO_JSVAL(arrobj);
    fp->sp = sp;
    for (ri = 0; ri < n; ri++) {
        if (!OBJ_SET_PROPERTY(cx, arrobj, INT_TO_JSID((jsint) ri),
                              &fp->argv[rslot + ri]))
            return JS_FALSE;
    }
    *spp = sp;
    return JS_TRUE;
}
