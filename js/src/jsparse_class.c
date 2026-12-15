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
 * JS parser.
 *
 * This is a recursive-descent parser for the JavaScript language specified by
 * "The JavaScript 1.5 Language Specification".  It uses lexical and semantic
 * feedback to disambiguate non-LL(1) structures.  It generates trees of nodes
 * induced by the recursive parsing (not precise syntax trees, see jsparse.h).
 * After tree construction, it rewrites trees to fold constants and evaluate
 * compile-time expressions.  Finally, it calls js_EmitTree (see jsemit.h) to
 * generate bytecode.
 *
 * This parser attempts no error recovery.
 */

/*
 * RetroZilla (card 194): ES6 class seam extracted from jsparse.c into its
 * own translation unit (jsparse_class.c): ParseClass, computed class keys,
 * accessors and the super-rewriting desugar helpers.
 */

#include "jsstddef.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "jstypes.h"
#include "jsarena.h" /* Added by JSIFY */
#include "jsutil.h" /* Added by JSIFY */
#include "jsapi.h"
#include "jsarray.h"
#include "jsatom.h"
#include "jscntxt.h"
#include "jsconfig.h"
#include "jsemit.h"
#include "jsfun.h"
#include "jsinterp.h"
#include "jslock.h"
#include "jsnum.h"
#include "jsprf.h"
#include "jsobj.h"
#include "jsopcode.h"
#include "jsparse.h"
#include "jsscan.h"
#include "jsscope.h"
#include "jsscript.h"
#include "jsstr.h"

#if JS_HAS_XML_SUPPORT
#include "jsxml.h"
#endif

#ifndef RZ_TCF_STRICT
#define RZ_TCF_STRICT 0x8000
#endif

JSBool js_PrependNewTargetGuard(JSContext *cx, JSTokenStream *ts,
                                JSTreeContext *tc, JSParseNode *fnNode,
                                JSBool requireNew);

#if JS_HAS_DESTRUCTURING
#include "jsdhash.h"
#endif

#include "jsparse_internal.h"

/* RetroZilla (card 041): ES6 class declarations/expressions, desugared at
   parse time to prototype-chain assignments:
     class Name extends Super { constructor(a){ super(a); } m(){} static s(){} }
   becomes roughly
     var Name = function Name(a){ Super.call(this, a); };
     Name.prototype = {}; Name.prototype.__proto__ = Super.prototype;
     Name.prototype.constructor = Name;
     Name.prototype.m = function m(){}; Name.s = function s(){};               */

JSParseNode *
ClassNameNode(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
              JSAtom *atom, JSOp op)
{
    JSParseNode *pn = NewParseNode(cx, ts, PN_NAME, tc);
    if (!pn)
        return NULL;
    pn->pn_type = TOK_NAME;
    pn->pn_op = op;
    pn->pn_atom = atom;
    pn->pn_expr = NULL;
    pn->pn_slot = -1;
    pn->pn_attrs = 0;
    return pn;
}

JSParseNode *
ClassDotNode(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
             JSParseNode *obj, JSAtom *atom)
{
    JSParseNode *pn = NewParseNode(cx, ts, PN_NAME, tc);
    if (!pn)
        return NULL;
    pn->pn_type = TOK_DOT;
    pn->pn_op = JSOP_GETPROP;
    pn->pn_atom = atom;
    pn->pn_expr = obj;
    pn->pn_slot = -1;
    pn->pn_attrs = 0;
    return pn;
}

JSParseNode *
ClassThisNode(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc)
{
    JSParseNode *pn = NewParseNode(cx, ts, PN_NULLARY, tc);
    if (!pn)
        return NULL;
    pn->pn_type = TOK_PRIMARY;
    pn->pn_op = JSOP_THIS;
    return pn;
}


/* Deep-copy an expression parse node so the class desugar never shares nodes
   (RecycleTree assumes the tree is not a DAG). */
JSParseNode *
CloneExprNode(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
              JSParseNode *pn)
{
    JSParseNode *copy, *k, **tailp;
    if (!pn)
        return NULL;
    copy = NewParseNode(cx, ts, pn->pn_arity, tc);
    if (!copy)
        return NULL;
    *copy = *pn;
    copy->pn_next = NULL;
    switch (pn->pn_arity) {
      case PN_LIST:
        copy->pn_head = NULL;
        copy->pn_count = 0;
        tailp = &copy->pn_head;
        copy->pn_tail = tailp;
        for (k = pn->pn_head; k; k = k->pn_next) {
            JSParseNode *kc = CloneExprNode(cx, ts, tc, k);
            if (!kc)
                return NULL;
            *tailp = kc;
            tailp = &kc->pn_next;
            copy->pn_count++;
        }
        copy->pn_tail = tailp;
        break;
      case PN_UNARY:
        copy->pn_kid = CloneExprNode(cx, ts, tc, pn->pn_kid);
        if (pn->pn_kid && !copy->pn_kid)
            return NULL;
        break;
      case PN_BINARY:
        copy->pn_left = CloneExprNode(cx, ts, tc, pn->pn_left);
        copy->pn_right = CloneExprNode(cx, ts, tc, pn->pn_right);
        if ((pn->pn_left && !copy->pn_left) || (pn->pn_right && !copy->pn_right))
            return NULL;
        break;
      case PN_TERNARY:
        copy->pn_kid1 = CloneExprNode(cx, ts, tc, pn->pn_kid1);
        copy->pn_kid2 = CloneExprNode(cx, ts, tc, pn->pn_kid2);
        copy->pn_kid3 = CloneExprNode(cx, ts, tc, pn->pn_kid3);
        if ((pn->pn_kid1 && !copy->pn_kid1) || (pn->pn_kid2 && !copy->pn_kid2) ||
            (pn->pn_kid3 && !copy->pn_kid3))
            return NULL;
        break;
      case PN_NAME:
        copy->pn_expr = CloneExprNode(cx, ts, tc, pn->pn_expr);
        if (pn->pn_expr && !copy->pn_expr)
            return NULL;
        break;
      default:
        break;
    }
    return copy;
}

/* Build (typeof <expr> === "<typeStr>") parse node. */
static JSParseNode *
ClassTypeofEqCond(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
                  JSParseNode *expr, const char *typeStr, size_t typeLen)
{
    JSAtom *typeAtom;
    JSParseNode *typeofN, *strN;

    if (!expr)
        return NULL;
    typeAtom = js_Atomize(cx, typeStr, typeLen, 0);
    if (!typeAtom)
        return NULL;
    typeofN = NewParseNode(cx, ts, PN_UNARY, tc);
    strN = NewParseNode(cx, ts, PN_NAME, tc);
    if (!typeofN || !strN)
        return NULL;
    typeofN->pn_type = TOK_UNARYOP;
    typeofN->pn_op = JSOP_TYPEOF;
    typeofN->pn_kid = expr;
    strN->pn_type = TOK_STRING;
    strN->pn_op = JSOP_STRING;
    strN->pn_atom = typeAtom;
    strN->pn_expr = NULL;
    strN->pn_slot = -1;
    strN->pn_attrs = 0;
    return NewBinary(cx, TOK_EQOP, JSOP_NEW_EQ, typeofN, strN, tc);
}

/* Build (typeof <expr> === "function") parse node. */
static JSParseNode *
ClassTypeofFnCond(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
                  JSParseNode *expr)
{
    return ClassTypeofEqCond(cx, ts, tc, expr, "function", 8);
}

/* Build a local-slot access node (JSOP_GETLOCAL or JSOP_SETLOCAL). */
static JSParseNode *
ClassLocalNode(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
               JSOp op, jsint slot)
{
    JSParseNode *pn;
    const char *name;
    JSAtom *atom;

    name = (slot == 0 || (slot & 1) == 0) ? "$rz_this" : "$rz_sup";
    atom = js_Atomize(cx, name, strlen(name), 0);
    if (!atom)
        return NULL;
    pn = NewParseNode(cx, ts, PN_NAME, tc);
    if (!pn)
        return NULL;
    pn->pn_type = TOK_NAME;
    pn->pn_op = (op == JSOP_SETLOCAL) ? JSOP_SETNAME : JSOP_NAME;
    pn->pn_atom = atom;
    pn->pn_expr = NULL;
    pn->pn_slot = -1;
    pn->pn_attrs = 0;
    return pn;
}

/* Allocate two hidden local var slots on ctorFn for derived-class this/super
   adoption so super() returning a new builtin instance (Array, Error)
   replaces `this` and preserves the subclass prototype. */
static JSBool
AllocCtorLocalSlots(JSContext *cx, JSParseNode *ctorFn,
                    jsint *thisSlotp, jsint *supp)
{
    JSObject *funObj;
    JSFunction *fun;
    JSAtom *thisAtom;
    JSAtom *supAtom;
    jsint tSlot, sSlot;

    funObj = ATOM_TO_OBJECT(ctorFn->pn_funAtom);
    fun = (JSFunction *)JS_GetPrivate(cx, funObj);
    if (!fun || (uint32)fun->u.i.nvars + 2 >= JS_BIT(16))
        return JS_FALSE;
    thisAtom = js_Atomize(cx, "$rz_this", 8, 0);
    supAtom = js_Atomize(cx, "$rz_sup", 7, 0);
    if (!thisAtom || !supAtom)
        return JS_FALSE;
    tSlot = (jsint)fun->u.i.nvars++;
    sSlot = (jsint)fun->u.i.nvars++;
    if (!js_AddHiddenProperty(cx, funObj, ATOM_TO_JSID(thisAtom),
                              js_GetLocalVariable, js_SetLocalVariable,
                              SPROP_INVALID_SLOT, JSPROP_PERMANENT,
                              SPROP_HAS_SHORTID, tSlot) ||
        !js_AddHiddenProperty(cx, funObj, ATOM_TO_JSID(supAtom),
                              js_GetLocalVariable, js_SetLocalVariable,
                              SPROP_INVALID_SLOT, JSPROP_PERMANENT,
                              SPROP_HAS_SHORTID, sSlot)) {
        return JS_FALSE;
    }
    *thisSlotp = 0;
    *supp = 1;
    return JS_TRUE;
}

/* Build (sup && (typeof sup === "object" || typeof sup === "function")). */
static JSParseNode *
ClassObjOrFnCond(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
                 jsint supSlot)
{
    JSParseNode *sup1, *sup2, *sup3, *isObj, *isFn, *orExpr;

    sup1 = ClassLocalNode(cx, ts, tc, JSOP_GETLOCAL, supSlot);
    sup2 = ClassLocalNode(cx, ts, tc, JSOP_GETLOCAL, supSlot);
    sup3 = ClassLocalNode(cx, ts, tc, JSOP_GETLOCAL, supSlot);
    if (!sup1 || !sup2 || !sup3)
        return NULL;
    isObj = ClassTypeofEqCond(cx, ts, tc, sup2, "object", 6);
    isFn = ClassTypeofEqCond(cx, ts, tc, sup3, "function", 8);
    if (!isObj || !isFn)
        return NULL;
    orExpr = NewBinary(cx, TOK_OR, JSOP_OR, isObj, isFn, tc);
    if (!orExpr)
        return NULL;
    return NewBinary(cx, TOK_AND, JSOP_AND, sup1, orExpr, tc);
}

/* Build ($sup = callExpr,
          ($sup && (typeof $sup === "object" || typeof $sup === "function") &&
           $sup !== $this)
          ? ($sup.__proto__ = $this.__proto__, $this = $sup)
          : $this). */
static JSParseNode *
ClassBuildSuperAdoptExpr(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
                         JSParseNode *callExpr, JSAtom *protoAtom,
                         jsint thisSlot, jsint supSlot)
{
    JSParseNode *supSet, *supAssign, *objCond, *supNeq, *thisNeq, *neq, *cond;
    JSParseNode *protoLhs, *protoRhs, *protoAssign, *thisSet, *supGet, *thisAssign;
    JSParseNode *thenComma, *elseThis, *tern, *outerComma;

    supSet = ClassLocalNode(cx, ts, tc, JSOP_SETLOCAL, supSlot);
    supAssign = NewBinary(cx, TOK_ASSIGN, JSOP_NOP, supSet, callExpr, tc);
    objCond = ClassObjOrFnCond(cx, ts, tc, supSlot);
    supNeq = ClassLocalNode(cx, ts, tc, JSOP_GETLOCAL, supSlot);
    thisNeq = ClassLocalNode(cx, ts, tc, JSOP_GETLOCAL, thisSlot);
    neq = NewBinary(cx, TOK_EQOP, JSOP_NEW_NE, supNeq, thisNeq, tc);
    cond = NewBinary(cx, TOK_AND, JSOP_AND, objCond, neq, tc);
    protoLhs = ClassDotNode(cx, ts, tc,
                            ClassLocalNode(cx, ts, tc, JSOP_GETLOCAL, supSlot),
                            protoAtom);
    if (protoLhs)
        protoLhs->pn_op = JSOP_SETPROP;
    protoRhs = ClassDotNode(cx, ts, tc,
                            ClassLocalNode(cx, ts, tc, JSOP_GETLOCAL, thisSlot),
                            protoAtom);
    protoAssign = NewBinary(cx, TOK_ASSIGN, JSOP_NOP, protoLhs, protoRhs, tc);
    thisSet = ClassLocalNode(cx, ts, tc, JSOP_SETLOCAL, thisSlot);
    supGet = ClassLocalNode(cx, ts, tc, JSOP_GETLOCAL, supSlot);
    thisAssign = NewBinary(cx, TOK_ASSIGN, JSOP_NOP, thisSet, supGet, tc);
    thenComma = NewParseNode(cx, ts, PN_LIST, tc);
    elseThis = ClassLocalNode(cx, ts, tc, JSOP_GETLOCAL, thisSlot);
    tern = NewParseNode(cx, ts, PN_TERNARY, tc);
    outerComma = NewParseNode(cx, ts, PN_LIST, tc);
    if (!supSet || !supAssign || !objCond || !supNeq || !thisNeq || !neq ||
        !cond || !protoLhs || !protoRhs || !protoAssign || !thisSet ||
        !supGet || !thisAssign || !thenComma || !elseThis || !tern ||
        !outerComma)
        return NULL;
    thenComma->pn_type = TOK_COMMA;
    thenComma->pn_op = JSOP_NOP;
    PN_INIT_LIST_1(thenComma, protoAssign);
    PN_APPEND(thenComma, thisAssign);
    tern->pn_type = TOK_HOOK;
    tern->pn_op = JSOP_NOP;
    tern->pn_kid1 = cond;
    tern->pn_kid2 = thenComma;
    tern->pn_kid3 = elseThis;
    outerComma->pn_type = TOK_COMMA;
    outerComma->pn_op = JSOP_NOP;
    PN_INIT_LIST_1(outerComma, supAssign);
    PN_APPEND(outerComma, tern);
    return outerComma;
}

/* Build ($sup = expr,
          ($sup && (typeof $sup === "object" || typeof $sup === "function"))
          ? $sup : $this) for derived constructor return statements. */
static JSParseNode *
ClassBuildReturnGuardExpr(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
                          JSParseNode *expr, jsint thisSlot, jsint supSlot)
{
    JSParseNode *supSet, *supAssign, *cond, *thenSup, *elseThis, *tern, *comma;

    supSet = ClassLocalNode(cx, ts, tc, JSOP_SETLOCAL, supSlot);
    supAssign = NewBinary(cx, TOK_ASSIGN, JSOP_NOP, supSet, expr, tc);
    cond = ClassObjOrFnCond(cx, ts, tc, supSlot);
    thenSup = ClassLocalNode(cx, ts, tc, JSOP_GETLOCAL, supSlot);
    elseThis = ClassLocalNode(cx, ts, tc, JSOP_GETLOCAL, thisSlot);
    tern = NewParseNode(cx, ts, PN_TERNARY, tc);
    comma = NewParseNode(cx, ts, PN_LIST, tc);
    if (!supSet || !supAssign || !cond || !thenSup || !elseThis || !tern ||
        !comma)
        return NULL;
    tern->pn_type = TOK_HOOK;
    tern->pn_op = JSOP_NOP;
    tern->pn_kid1 = cond;
    tern->pn_kid2 = thenSup;
    tern->pn_kid3 = elseThis;
    comma->pn_type = TOK_COMMA;
    comma->pn_op = JSOP_NOP;
    PN_INIT_LIST_1(comma, supAssign);
    PN_APPEND(comma, tern);
    return comma;
}

/* Build (typeof Super.<methAtom> === "function"
          ? Super.<methAtom>(<thisExpr>, args...) : <thisExpr>)
   and, when thisSlot >= 0, wrap in ClassBuildSuperAdoptExpr into pn. */
static JSBool
RewriteSuperCallInPlace(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
                        JSParseNode *pn, JSParseNode *superExpr,
                        JSAtom *methAtom, JSParseNode *args,
                        JSAtom *protoAtom, jsint thisSlot, jsint supSlot)
{
    JSParseNode *superCopy1, *superCopy2, *condDot, *cond, *dot;
    JSParseNode *callNode, *thisN, *thisN2, *last, *hookNode, *adopted;
    uint32 count;

    superCopy1 = CloneExprNode(cx, ts, tc, superExpr);
    superCopy2 = CloneExprNode(cx, ts, tc, superExpr);
    condDot = ClassDotNode(cx, ts, tc, superCopy1, methAtom);
    cond = ClassTypeofFnCond(cx, ts, tc, condDot);
    dot = ClassDotNode(cx, ts, tc, superCopy2, methAtom);
    thisN = (thisSlot >= 0) ? ClassLocalNode(cx, ts, tc, JSOP_GETLOCAL, thisSlot)
                            : ClassThisNode(cx, ts, tc);
    thisN2 = (thisSlot >= 0) ? ClassLocalNode(cx, ts, tc, JSOP_GETLOCAL, thisSlot)
                             : ClassThisNode(cx, ts, tc);
    callNode = NewParseNode(cx, ts, PN_LIST, tc);
    if (!superCopy1 || !superCopy2 || !condDot || !cond || !dot ||
        !thisN || !thisN2 || !callNode)
        return JS_FALSE;
    callNode->pn_type = TOK_LP;
    callNode->pn_op = JSOP_CALL;
    callNode->pn_head = dot;
    dot->pn_next = thisN;
    thisN->pn_next = args;
    count = 2;
    if (!args) {
        callNode->pn_tail = &thisN->pn_next;
    } else {
        last = args;
        count++;
        while (last->pn_next) {
            last = last->pn_next;
            count++;
        }
        callNode->pn_tail = &last->pn_next;
    }
    callNode->pn_count = count;

    if (thisSlot >= 0) {
        hookNode = NewParseNode(cx, ts, PN_TERNARY, tc);
        if (!hookNode)
            return JS_FALSE;
        hookNode->pn_type = TOK_HOOK;
        hookNode->pn_op = JSOP_NOP;
        hookNode->pn_kid1 = cond;
        hookNode->pn_kid2 = callNode;
        hookNode->pn_kid3 = thisN2;
        adopted = ClassBuildSuperAdoptExpr(cx, ts, tc, hookNode, protoAtom,
                                           thisSlot, supSlot);
        if (!adopted)
            return JS_FALSE;
        pn->pn_arity = PN_LIST;
        pn->pn_type = TOK_COMMA;
        pn->pn_op = JSOP_NOP;
        pn->pn_head = adopted->pn_head;
        pn->pn_tail = adopted->pn_tail;
        pn->pn_count = adopted->pn_count;
    } else {
        pn->pn_arity = PN_TERNARY;
        pn->pn_type = TOK_HOOK;
        pn->pn_op = JSOP_NOP;
        pn->pn_kid1 = cond;
        pn->pn_kid2 = callNode;
        pn->pn_kid3 = thisN2;
    }
    return JS_TRUE;
}

/* Rewrite `this` and `return` statements in a derived constructor body
   (excluding nested functions) to use the adopted `$this` local slot. */
static JSBool
RewriteCtorThisAndReturn(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
                         JSParseNode *pn, jsint thisSlot, jsint supSlot)
{
    JSParseNode *k;

    if (!pn)
        return JS_TRUE;
    if (pn->pn_type == TOK_FUNCTION)
        return JS_TRUE;
    if (pn->pn_type == TOK_PRIMARY && pn->pn_op == JSOP_THIS) {
        JSAtom *thisAtom = js_Atomize(cx, "$rz_this", 8, 0);
        if (!thisAtom)
            return JS_FALSE;
        pn->pn_arity = PN_NAME;
        pn->pn_type = TOK_NAME;
        pn->pn_op = JSOP_NAME;
        pn->pn_atom = thisAtom;
        pn->pn_expr = NULL;
        pn->pn_slot = -1;
        pn->pn_attrs = 0;
        return JS_TRUE;
    }
    if (pn->pn_type == TOK_RETURN) {
        if (!pn->pn_kid) {
            pn->pn_kid = ClassLocalNode(cx, ts, tc, JSOP_GETLOCAL, thisSlot);
            return pn->pn_kid != NULL;
        }
        if (!RewriteCtorThisAndReturn(cx, ts, tc, pn->pn_kid,
                                      thisSlot, supSlot))
            return JS_FALSE;
        pn->pn_kid = ClassBuildReturnGuardExpr(cx, ts, tc, pn->pn_kid,
                                               thisSlot, supSlot);
        return pn->pn_kid != NULL;
    }
    switch (pn->pn_arity) {
      case PN_LIST:
        for (k = pn->pn_head; k; k = k->pn_next) {
            if (!RewriteCtorThisAndReturn(cx, ts, tc, k, thisSlot, supSlot))
                return JS_FALSE;
        }
        break;
      case PN_UNARY:
        if (!RewriteCtorThisAndReturn(cx, ts, tc, pn->pn_kid,
                                      thisSlot, supSlot))
            return JS_FALSE;
        break;
      case PN_BINARY:
        if (!RewriteCtorThisAndReturn(cx, ts, tc, pn->pn_left,
                                      thisSlot, supSlot) ||
            !RewriteCtorThisAndReturn(cx, ts, tc, pn->pn_right,
                                      thisSlot, supSlot))
            return JS_FALSE;
        break;
      case PN_TERNARY:
        if (!RewriteCtorThisAndReturn(cx, ts, tc, pn->pn_kid1,
                                      thisSlot, supSlot) ||
            !RewriteCtorThisAndReturn(cx, ts, tc, pn->pn_kid2,
                                      thisSlot, supSlot) ||
            !RewriteCtorThisAndReturn(cx, ts, tc, pn->pn_kid3,
                                      thisSlot, supSlot))
            return JS_FALSE;
        break;
      case PN_NAME:
        if (!RewriteCtorThisAndReturn(cx, ts, tc, pn->pn_expr,
                                      thisSlot, supSlot))
            return JS_FALSE;
        break;
      default:
        break;
    }
    return JS_TRUE;
}

/* Return JS_TRUE if pn (a TOK_FUNCTION node) is an ES6 arrow function or an
   arrow wrapper function `(function(__arrow_this...) { return <arrow>; })`. */
static JSBool
IsArrowOrWrapperFn(JSContext *cx, JSParseNode *pn, JSBool *isArrowp)
{
    JSObject *funObj;
    JSFunction *fun;
    JSParseNode *body, *ret;
    JSBool dummy;

    *isArrowp = JS_FALSE;
    if (!pn || pn->pn_type != TOK_FUNCTION || !pn->pn_funAtom)
        return JS_FALSE;
    funObj = ATOM_TO_OBJECT(pn->pn_funAtom);
    fun = funObj ? (JSFunction *)JS_GetPrivate(cx, funObj) : NULL;
    if (fun && (fun->flags & JSFUN_ARROW)) {
        *isArrowp = JS_TRUE;
        return JS_TRUE;
    }
    body = pn->pn_body;
    if (body && body->pn_type == TOK_LC && body->pn_arity == PN_LIST &&
        body->pn_count == 1 && body->pn_head) {
        ret = body->pn_head;
        if (ret->pn_type == TOK_RETURN && ret->pn_kid &&
            ret->pn_kid->pn_type == TOK_FUNCTION) {
            return IsArrowOrWrapperFn(cx, ret->pn_kid, &dummy);
        }
    }
    return JS_FALSE;
}

/* Report a parse-time SyntaxError if pn contains any super(...) call. */
static JSBool
HasInvalidSuperCall(JSContext *cx, JSTokenStream *ts, JSParseNode *pn,
                    JSAtom *superAtom, JSAtom *applyAtom)
{
    JSParseNode *k, *callee;

    if (!pn)
        return JS_TRUE;
    if (pn->pn_type == TOK_LP && pn->pn_op == JSOP_CALL && pn->pn_head) {
        callee = pn->pn_head;
        if ((callee->pn_type == TOK_NAME && callee->pn_arity == PN_NAME &&
             callee->pn_atom == superAtom) ||
            (callee->pn_type == TOK_DOT && callee->pn_expr &&
             callee->pn_expr->pn_type == TOK_NAME &&
             callee->pn_expr->pn_arity == PN_NAME &&
             callee->pn_expr->pn_atom == superAtom &&
             callee->pn_atom == applyAtom)) {
            js_ReportCompileErrorNumber(cx, ts, JSREPORT_TS | JSREPORT_ERROR,
                                        JSMSG_SYNTAX_ERROR);
            return JS_FALSE;
        }
    }
    switch (pn->pn_arity) {
      case PN_LIST:
        for (k = pn->pn_head; k; k = k->pn_next) {
            if (!HasInvalidSuperCall(cx, ts, k, superAtom, applyAtom))
                return JS_FALSE;
        }
        break;
      case PN_UNARY:
        return HasInvalidSuperCall(cx, ts, pn->pn_kid, superAtom, applyAtom);
      case PN_BINARY:
        return HasInvalidSuperCall(cx, ts, pn->pn_left, superAtom, applyAtom) &&
               HasInvalidSuperCall(cx, ts, pn->pn_right, superAtom, applyAtom);
      case PN_TERNARY:
        return HasInvalidSuperCall(cx, ts, pn->pn_kid1, superAtom, applyAtom) &&
               HasInvalidSuperCall(cx, ts, pn->pn_kid2, superAtom, applyAtom) &&
               HasInvalidSuperCall(cx, ts, pn->pn_kid3, superAtom, applyAtom);
      case PN_NAME:
        return HasInvalidSuperCall(cx, ts, pn->pn_expr, superAtom, applyAtom);
      case PN_FUNC:
        return HasInvalidSuperCall(cx, ts, pn->pn_body, superAtom, applyAtom);
      default:
        break;
    }
    return JS_TRUE;
}

/* Rewrite super references in a method body:
     super(args)      ->  typeof Super.call === "function" ? Super.call(this, args) : this
     super(...args)   ->  typeof Super.apply === "function" ? Super.apply(this, [args]) : this
     super.m(args)    ->  Super.prototype.m.call(this, args)
     super.m          ->  Super.prototype.m                                     */
static JSBool
RewriteSuperTree(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
                 JSParseNode *pn, JSParseNode *superExpr,
                 JSAtom *superAtom, JSAtom *prototypeAtom, JSAtom *callAtom,
                 JSAtom *applyAtom, JSAtom *protoAtom,
                 jsint thisSlot, jsint supSlot,
                 JSBool isCtor, JSBool inArrow, JSBool *arrowUsedp)
{
    JSParseNode *k, *dot, *thisN, *callee, *args;

    if (!pn)
        return JS_TRUE;
    /* Nested non-arrow functions have their own super binding; do not rewrite,
       but still reject invalid super(...) calls inside them.  Arrow functions
       inherit the enclosing super binding lexically. */
    if (pn->pn_type == TOK_FUNCTION) {
        JSBool isArrow = JS_FALSE;

        if (IsArrowOrWrapperFn(cx, pn, &isArrow)) {
            return RewriteSuperTree(cx, ts, tc, pn->pn_body, superExpr,
                                    superAtom, prototypeAtom, callAtom,
                                    applyAtom, protoAtom, thisSlot, supSlot,
                                    isCtor, isArrow ? JS_TRUE : inArrow,
                                    arrowUsedp);
        }
        return HasInvalidSuperCall(cx, ts, pn->pn_body, superAtom, applyAtom);
    }

    if (pn->pn_type == TOK_LP && pn->pn_op == JSOP_CALL && pn->pn_head) {
        callee = pn->pn_head;
        if (callee->pn_type == TOK_NAME && callee->pn_arity == PN_NAME &&
            callee->pn_atom == superAtom) {
            /* super(args) ->
               typeof Super.call === "function" ? Super.call(this, args) : this */
            if (!isCtor) {
                js_ReportCompileErrorNumber(cx, ts, JSREPORT_TS | JSREPORT_ERROR,
                                            JSMSG_SYNTAX_ERROR);
                return JS_FALSE;
            }
            if (inArrow && arrowUsedp)
                *arrowUsedp = JS_TRUE;
            args = callee->pn_next;
            for (k = args; k; k = k->pn_next) {
                if (!RewriteSuperTree(cx, ts, tc, k, superExpr, superAtom,
                                      prototypeAtom, callAtom, applyAtom,
                                      protoAtom, thisSlot, supSlot,
                                      isCtor, inArrow, arrowUsedp))
                    return JS_FALSE;
            }
            return RewriteSuperCallInPlace(cx, ts, tc, pn, superExpr, callAtom,
                                           args, protoAtom, thisSlot, supSlot);
        }
        if (callee->pn_type == TOK_DOT && callee->pn_expr &&
            callee->pn_expr->pn_type == TOK_NAME &&
            callee->pn_expr->pn_arity == PN_NAME &&
            callee->pn_expr->pn_atom == superAtom &&
            callee->pn_atom == applyAtom) {
            /* super(...args) was desugared to super.apply(null, [args]);
               rewrite to typeof Super.apply === "function"
                          ? Super.apply(this, [args]) : this */
            if (!isCtor) {
                js_ReportCompileErrorNumber(cx, ts, JSREPORT_TS | JSREPORT_ERROR,
                                            JSMSG_SYNTAX_ERROR);
                return JS_FALSE;
            }
            if (inArrow && arrowUsedp)
                *arrowUsedp = JS_TRUE;
            args = callee->pn_next;
            if (args)
                args = args->pn_next;   /* skip the null thisArg */
            for (k = args; k; k = k->pn_next) {
                if (!RewriteSuperTree(cx, ts, tc, k, superExpr, superAtom,
                                      prototypeAtom, callAtom, applyAtom,
                                      protoAtom, thisSlot, supSlot,
                                      isCtor, inArrow, arrowUsedp))
                    return JS_FALSE;
            }
            return RewriteSuperCallInPlace(cx, ts, tc, pn, superExpr, applyAtom,
                                           args, protoAtom, thisSlot, supSlot);
        }
        if (callee->pn_type == TOK_DOT && callee->pn_expr &&
            callee->pn_expr->pn_type == TOK_NAME &&
            callee->pn_expr->pn_arity == PN_NAME &&
            callee->pn_expr->pn_atom == superAtom) {
            /* super.m(args) -> Super.prototype.m.call(this, args) */
            args = callee->pn_next;
            for (k = args; k; k = k->pn_next) {
                if (!RewriteSuperTree(cx, ts, tc, k, superExpr, superAtom,
                                      prototypeAtom, callAtom, applyAtom,
                                      protoAtom, thisSlot, supSlot,
                                      isCtor, inArrow, arrowUsedp))
                    return JS_FALSE;
            }
            superExpr = CloneExprNode(cx, ts, tc, superExpr);
            dot = ClassDotNode(cx, ts, tc, superExpr, prototypeAtom);
            if (!dot || !superExpr)
                return JS_FALSE;
            callee->pn_expr = dot;
            dot = ClassDotNode(cx, ts, tc, callee, callAtom);
            if (thisSlot >= 0) {
                if (inArrow && arrowUsedp)
                    *arrowUsedp = JS_TRUE;
                thisN = ClassLocalNode(cx, ts, tc, JSOP_GETLOCAL, thisSlot);
            } else if (inArrow) {
                JSAtom *arrowThisAtom = js_Atomize(cx, "__arrow_this", 12, 0);
                if (!arrowThisAtom)
                    return JS_FALSE;
                thisN = ClassNameNode(cx, ts, tc, arrowThisAtom, JSOP_NAME);
            } else {
                thisN = ClassThisNode(cx, ts, tc);
            }
            if (!dot || !thisN)
                return JS_FALSE;
            pn->pn_head = dot;
            dot->pn_next = thisN;
            thisN->pn_next = args;
            pn->pn_count++;
            if (!args)
                pn->pn_tail = &thisN->pn_next;
            return JS_TRUE;
        }
    }
    if (pn->pn_type == TOK_DOT && pn->pn_expr &&
        pn->pn_expr->pn_type == TOK_NAME && pn->pn_expr->pn_arity == PN_NAME &&
        pn->pn_expr->pn_atom == superAtom) {
        /* super.m -> Super.prototype.m */
        superExpr = CloneExprNode(cx, ts, tc, superExpr);
        dot = ClassDotNode(cx, ts, tc, superExpr, prototypeAtom);
        if (!dot || !superExpr)
            return JS_FALSE;
        pn->pn_expr = dot;
    }
    switch (pn->pn_arity) {
      case PN_LIST:
        for (k = pn->pn_head; k; k = k->pn_next) {
            if (!RewriteSuperTree(cx, ts, tc, k, superExpr, superAtom,
                                  prototypeAtom, callAtom, applyAtom,
                                  protoAtom, thisSlot, supSlot,
                                  isCtor, inArrow, arrowUsedp))
                return JS_FALSE;
        }
        break;
      case PN_UNARY:
        if (!RewriteSuperTree(cx, ts, tc, pn->pn_kid, superExpr, superAtom,
                              prototypeAtom, callAtom, applyAtom,
                              protoAtom, thisSlot, supSlot,
                              isCtor, inArrow, arrowUsedp))
            return JS_FALSE;
        break;
      case PN_BINARY:
        if (!RewriteSuperTree(cx, ts, tc, pn->pn_left, superExpr, superAtom,
                              prototypeAtom, callAtom, applyAtom,
                              protoAtom, thisSlot, supSlot,
                              isCtor, inArrow, arrowUsedp) ||
            !RewriteSuperTree(cx, ts, tc, pn->pn_right, superExpr, superAtom,
                              prototypeAtom, callAtom, applyAtom,
                              protoAtom, thisSlot, supSlot,
                              isCtor, inArrow, arrowUsedp))
            return JS_FALSE;
        break;
      case PN_TERNARY:
        if (!RewriteSuperTree(cx, ts, tc, pn->pn_kid1, superExpr, superAtom,
                              prototypeAtom, callAtom, applyAtom,
                              protoAtom, thisSlot, supSlot,
                              isCtor, inArrow, arrowUsedp) ||
            !RewriteSuperTree(cx, ts, tc, pn->pn_kid2, superExpr, superAtom,
                              prototypeAtom, callAtom, applyAtom,
                              protoAtom, thisSlot, supSlot,
                              isCtor, inArrow, arrowUsedp) ||
            !RewriteSuperTree(cx, ts, tc, pn->pn_kid3, superExpr, superAtom,
                              prototypeAtom, callAtom, applyAtom,
                              protoAtom, thisSlot, supSlot,
                              isCtor, inArrow, arrowUsedp))
            return JS_FALSE;
        break;
      case PN_NAME:
        if (!RewriteSuperTree(cx, ts, tc, pn->pn_expr, superExpr, superAtom,
                              prototypeAtom, callAtom, applyAtom,
                              protoAtom, thisSlot, supSlot,
                              isCtor, inArrow, arrowUsedp))
            return JS_FALSE;
        break;
      default:
        break;
    }

    return JS_TRUE;
}
/* Parse a class method as a function expression node, mirroring the core of
   FunctionDef (formals incl. destructuring/rest/defaults, then body).  The
   current token must be '('. */
extern JSParseNode *
MakeAsyncBody(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
              JSParseNode *genFnNode);

static JSParseNode *
ParseMethodFunction(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
                    JSAtom *funAtom, JSBool isGenerator, JSBool isAsync,
                    JSParseNode **innerBodyOut)
{
    JSParseNode *pn, *body, *item, *list = NULL;
    JSTreeContext funtc;
    JSFunction *fun, *outerFun;
    JSObject *varobj;
    JSAtom *objAtom, *outerObjAtom;
    JSTokenType tt;
    JSBool isAsyncGen;

    outerFun = NULL;
    outerObjAtom = NULL;
    isAsyncGen = JS_FALSE;
    varobj = cx->fp->varobj;
    fun = js_NewFunction(cx, NULL, NULL, 0, JSFUN_LAMBDA, varobj, funAtom);
    if (!fun)
        return NULL;
    objAtom = js_AtomizeObject(cx, fun->object, 0);
    if (!objAtom)
        return NULL;
    TREE_CONTEXT_INIT(&funtc);
    funtc.flags |= (tc->flags & RZ_TCF_STRICT);
#if JS_HAS_GENERATORS
    if (isGenerator)
        funtc.flags |= TCF_FUN_IS_GENERATOR;
#endif
    if (isAsync) {
#if JS_HAS_GENERATORS
        isAsyncGen = isGenerator;
#endif
        outerFun = fun;
        outerObjAtom = objAtom;
        fun = js_NewFunction(cx, NULL, NULL, 0, JSFUN_LAMBDA, varobj, NULL);
        if (!fun)
            return NULL;
        objAtom = js_AtomizeObject(cx, fun->object, 0);
        if (!objAtom)
            return NULL;
        isGenerator = JS_TRUE;
#if JS_HAS_GENERATORS
        funtc.flags |= TCF_FUN_IS_GENERATOR;
#endif
        funtc.flags |= TCF_FUN_IS_ASYNC;
        if (isAsyncGen)
            funtc.flags |= RZ_TCF_FUN_IS_ASYNC_GEN;
    }
    pn = NewParseNode(cx, ts, PN_FUNC, tc);
    if (!pn)
        return NULL;
    pn->pn_type = TOK_FUNCTION;
    MUST_MATCH_TOKEN(TOK_LP, JSMSG_PAREN_BEFORE_FORMAL);
    if (!js_MatchToken(cx, ts, TOK_RP)) {
        BindData data;
        JSBool sawRest;

        data.pn = NULL;
        data.ts = ts;
        data.obj = fun->object;
        data.op = JSOP_NOP;
        data.binder = BindArg;
        data.u.arg.fun = fun;

        do {
            sawRest = JS_FALSE;
            tt = js_GetToken(cx, ts);
            switch (tt) {
#if JS_HAS_DESTRUCTURING
              case TOK_LB:
              case TOK_LC:
              {
                JSParseNode *lhs, *rhs;
                jsint slot;

                /*
                 * A destructuring formal parameter turns into one or more
                 * local variables initialized from properties of a single
                 * anonymous positional parameter, so here we must tweak our
                 * binder and its data.
                 */
                data.op = JSOP_DEFVAR;
                data.binder = BindDestructuringArg;
                data.u.var.clasp = &js_FunctionClass;
                data.u.var.getter = js_GetLocalVariable;
                data.u.var.setter = js_SetLocalVariable;
                data.u.var.attrs = JSPROP_PERMANENT;

                /*
                 * Temporarily transfer the owneship of the recycle list to
                 * funtc. See bug 313967.
                 */
                funtc.nodeList = tc->nodeList;
                tc->nodeList = NULL;
                lhs = DestructuringExpr(cx, &data, &funtc, tt);
                tc->nodeList = funtc.nodeList;
                funtc.nodeList = NULL;
                if (!lhs)
                    return NULL;

                /*
                 * Restore the formal parameter binder in case there are more
                 * non-destructuring formals in the parameter list.
                 */
                data.binder = BindArg;

                /*
                 * Adjust fun->nargs to count the single anonymous positional
                 * parameter that is to be destructured.
                 */
                slot = fun->nargs;
                if (!BumpFormalCount(cx, fun))
                    return NULL;

                /*
                 * Synthesize a destructuring assignment from the single
                 * anonymous positional parameter into the destructuring
                 * left-hand-side expression and accumulate it in list.
                 */
                rhs = NewParseNode(cx, ts, PN_NAME, tc);
                if (!rhs)
                    return NULL;
                rhs->pn_type = TOK_NAME;
                rhs->pn_op = JSOP_GETARG;
                rhs->pn_atom = cx->runtime->atomState.emptyAtom;
                rhs->pn_expr = NULL;
                rhs->pn_slot = slot;
                rhs->pn_attrs = 0;

                item = NewBinary(cx, TOK_ASSIGN, JSOP_NOP, lhs, rhs, tc);
                if (!item)
                    return NULL;
                /* RetroZilla (card 039): default for a destructuring formal
                   parameter, e.g. function f([a] = []) -- the anonymous
                   positional parameter defaults when undefined. */
                if (js_MatchToken(cx, ts, TOK_ASSIGN)) {
                    JSParseNode *def, *get1, *get2, *num, *voidN, *cond, *tern, *item2;
                    def = AssignExpr(cx, ts, tc);
                    if (!def)
                        return NULL;
                    get1 = NewParseNode(cx, ts, PN_NAME, tc);
                    get2 = NewParseNode(cx, ts, PN_NAME, tc);
                    num  = NewParseNode(cx, ts, PN_NULLARY, tc);
                    voidN = NewParseNode(cx, ts, PN_UNARY, tc);
                    if (!get1 || !get2 || !num || !voidN)
                        return NULL;
                    num->pn_type = TOK_NUMBER;
                    num->pn_dval = 0;
                    voidN->pn_type = TOK_UNARYOP;
                    voidN->pn_op = JSOP_VOID;
                    voidN->pn_kid = num;
                    get1->pn_type = TOK_NAME;
                    get1->pn_op = JSOP_GETARG;
                    get1->pn_atom = cx->runtime->atomState.emptyAtom;
                    get1->pn_slot = slot;
                    get1->pn_expr = NULL;
                    get2->pn_type = TOK_NAME;
                    get2->pn_op = JSOP_GETARG;
                    get2->pn_atom = cx->runtime->atomState.emptyAtom;
                    get2->pn_slot = slot;
                    get2->pn_expr = NULL;
                    cond = NewBinary(cx, TOK_EQOP, JSOP_NEW_EQ, get1, voidN, tc);
                    tern = NewParseNode(cx, ts, PN_TERNARY, tc);
                    if (!cond || !tern)
                        return NULL;
                    tern->pn_type = TOK_HOOK;
                    tern->pn_op = JSOP_NOP;
                    tern->pn_kid1 = cond;
                    tern->pn_kid2 = def;
                    tern->pn_kid3 = get2;
                    item2 = NewBinary(cx, TOK_ASSIGN, JSOP_NOP, lhs, tern, tc);
                    if (!item2)
                        return NULL;
                    item = item2;
                }
                if (!list) {
                    list = NewParseNode(cx, ts, PN_LIST, tc);
                    if (!list)
                        return NULL;
                    list->pn_type = TOK_COMMA;
                    PN_INIT_LIST(list);
                }
                PN_APPEND(list, item);
                break;
              }
#endif /* JS_HAS_DESTRUCTURING */

              case TOK_TRIPLEDOT:
                {
                    /* RetroZilla (card 040): rest parameter ...rest */
                    JSAtom *paramAtom;
                    jsint paramSlot;
                    JSParseNode *lhs, *rest, *item2;
                    sawRest = JS_TRUE;
                    if (!js_MatchToken(cx, ts, TOK_NAME)) {
                        js_ReportCompileErrorNumber(cx, ts,
                                                    JSREPORT_TS | JSREPORT_ERROR,
                                                    JSMSG_MISSING_FORMAL);
                        return NULL;
                    }
                    paramAtom = CURRENT_TOKEN(ts).t_atom;
                    paramSlot = (jsint) fun->nargs;
                    if (!data.binder(cx, &data, paramAtom, tc))
                        return NULL;
                    /* synthesize: rest = <RESTARGS slot> */
                    lhs = NewParseNode(cx, ts, PN_NAME, tc);
                    rest = NewParseNode(cx, ts, PN_NULLARY, tc);
                    if (!lhs || !rest)
                        return NULL;
                    lhs->pn_type = TOK_NAME;
                    lhs->pn_op = JSOP_SETARG;
                    lhs->pn_atom = paramAtom;
                    lhs->pn_slot = paramSlot;
                    lhs->pn_expr = NULL;
                    rest->pn_type = TOK_RESTARG;
                    rest->pn_op = JSOP_RESTARGS;
                    rest->pn_slot = paramSlot;
                    item2 = NewBinary(cx, TOK_ASSIGN, JSOP_NOP, lhs, rest, tc);
                    if (!item2)
                        return NULL;
                    if (!list) {
                        list = NewParseNode(cx, ts, PN_LIST, tc);
                        if (!list)
                            return NULL;
                        list->pn_type = TOK_COMMA;
                        PN_INIT_LIST(list);
                    }
                    PN_APPEND(list, item2);
                }
                break;

              case TOK_NAME:
                {
                    JSAtom *paramAtom = CURRENT_TOKEN(ts).t_atom;
                    jsint paramSlot = (jsint) fun->nargs;
                    if (!data.binder(cx, &data, paramAtom, tc))
                        return NULL;
                    /* RetroZilla (card 039): default parameter x = expr.
                       Synthesize  x = (x === void 0) ? expr : x  and prepend
                       it to the body via the same list used for destructuring
                       formals. */
                    if (js_MatchToken(cx, ts, TOK_ASSIGN)) {
                        JSParseNode *def, *get1, *get2, *num, *voidN;
                        JSParseNode *cond, *tern, *lhs;
                        def = AssignExpr(cx, ts, tc);
                        if (!def)
                            return NULL;
                        get1 = NewParseNode(cx, ts, PN_NAME, tc);
                        get2 = NewParseNode(cx, ts, PN_NAME, tc);
                        lhs  = NewParseNode(cx, ts, PN_NAME, tc);
                        num  = NewParseNode(cx, ts, PN_NULLARY, tc);
                        voidN = NewParseNode(cx, ts, PN_UNARY, tc);
                        if (!get1 || !get2 || !lhs || !num || !voidN)
                            return NULL;
                        num->pn_type = TOK_NUMBER;
                        num->pn_dval = 0;
                        voidN->pn_type = TOK_UNARYOP;
                        voidN->pn_op = JSOP_VOID;
                        voidN->pn_kid = num;
                        get1->pn_type = TOK_NAME;
                        get1->pn_op = JSOP_GETARG;
                        get1->pn_atom = paramAtom;
                        get1->pn_slot = paramSlot;
                        get1->pn_expr = NULL;
                        get2->pn_type = TOK_NAME;
                        get2->pn_op = JSOP_GETARG;
                        get2->pn_atom = paramAtom;
                        get2->pn_slot = paramSlot;
                        get2->pn_expr = NULL;
                        lhs->pn_type = TOK_NAME;
                        lhs->pn_op = JSOP_SETARG;
                        lhs->pn_atom = paramAtom;
                        lhs->pn_slot = paramSlot;
                        lhs->pn_expr = NULL;
                        cond = NewBinary(cx, TOK_EQOP, JSOP_NEW_EQ, get1, voidN, tc);
                        if (!cond)
                            return NULL;
                        tern = NewParseNode(cx, ts, PN_TERNARY, tc);
                        if (!tern)
                            return NULL;
                        tern->pn_type = TOK_HOOK;
                        tern->pn_op = JSOP_NOP;
                        tern->pn_kid1 = cond;
                        tern->pn_kid2 = def;
                        tern->pn_kid3 = get2;
                        item = NewBinary(cx, TOK_ASSIGN, JSOP_NOP, lhs, tern, tc);
                        if (!item)
                            return NULL;
                        if (!list) {
                            list = NewParseNode(cx, ts, PN_LIST, tc);
                            if (!list)
                                return NULL;
                            list->pn_type = TOK_COMMA;
                            PN_INIT_LIST(list);
                        }
                        PN_APPEND(list, item);
                    }
                }
                break;

              default:
                js_ReportCompileErrorNumber(cx, ts,
                                            JSREPORT_TS | JSREPORT_ERROR,
                                            JSMSG_MISSING_FORMAL);
                return NULL;
            }
            if (!js_MatchToken(cx, ts, TOK_COMMA))
                break;
            if (sawRest) {
                js_ReportCompileErrorNumber(cx, ts,
                                            JSREPORT_TS | JSREPORT_ERROR,
                                            JSMSG_SYNTAX_ERROR);
                return NULL;
            }
        } while (js_PeekToken(cx, ts) != TOK_RP);

        MUST_MATCH_TOKEN(TOK_RP, JSMSG_PAREN_AFTER_FORMAL);
    }
    MUST_MATCH_TOKEN(TOK_LC, JSMSG_CURLY_BEFORE_BODY);
    pn->pn_pos.begin = CURRENT_TOKEN(ts).pos.begin;

    /*
     * Temporarily transfer the owneship of the recycle list to funtc.
     * See bug 313967.
     */
    funtc.nodeList = tc->nodeList;
    tc->nodeList = NULL;
    body = FunctionBody(cx, ts, fun, &funtc);
    tc->nodeList = funtc.nodeList;
    funtc.nodeList = NULL;

    if (!body)
        return NULL;

    MUST_MATCH_TOKEN(TOK_RC, JSMSG_CURLY_AFTER_BODY);
    pn->pn_pos.end = CURRENT_TOKEN(ts).pos.end;

#if JS_HAS_DESTRUCTURING
    if (list) {
        if (body->pn_arity != PN_LIST) {
            JSParseNode *block;

            JS_ASSERT(body->pn_type == TOK_LEXICALSCOPE);
            JS_ASSERT(body->pn_arity == PN_NAME);

            block = NewParseNode(cx, ts, PN_LIST, tc);
            if (!block)
                return NULL;
            block->pn_type = TOK_BODY;
            block->pn_pos = body->pn_pos;
            PN_INIT_LIST_1(block, body);

            body = block;
        }

        item = NewParseNode(cx, ts, PN_UNARY, tc);
        if (!item)
            return NULL;

        item->pn_type = TOK_SEMI;
        item->pn_pos.begin = item->pn_pos.end = body->pn_pos.begin;
        item->pn_kid = list;
        item->pn_next = body->pn_head;
        body->pn_head = item;
        if (body->pn_tail == &body->pn_head)
            body->pn_tail = &item->pn_next;
        ++body->pn_count;
    }
#endif

    if (funtc.flags & TCF_FUN_HEAVYWEIGHT) {
        fun->flags |= JSFUN_HEAVYWEIGHT;
        tc->flags |= TCF_FUN_HEAVYWEIGHT;
    }

    if (innerBodyOut)
        *innerBodyOut = body;

    if (isAsync) {
        JSParseNode *genFnNode;
        JSTreeContext outertc;

        genFnNode = NewParseNode(cx, ts, PN_FUNC, tc);
        if (!genFnNode)
            return NULL;
        genFnNode->pn_type = TOK_FUNCTION;
        genFnNode->pn_op = JSOP_ANONFUNOBJ;
        genFnNode->pn_funAtom = objAtom;
        genFnNode->pn_body = body;
        genFnNode->pn_flags = funtc.flags & (TCF_FUN_FLAGS | TCF_HAS_DEFXMLNS);
        genFnNode->pn_tryCount = funtc.tryCount;
        TREE_CONTEXT_FINISH(&funtc);

        outerFun->nargs = fun->nargs;
        outerFun->flags |= JSFUN_INTERPRETED | JSFUN_HEAVYWEIGHT;
        fun = outerFun;
        objAtom = outerObjAtom;
        TREE_CONTEXT_INIT(&outertc);
        outertc.flags |= TCF_IN_FUNCTION | TCF_FUN_HEAVYWEIGHT;
        body = isAsyncGen
               ? MakeAsyncGenBody(cx, ts, &outertc, outerFun, genFnNode)
               : MakeAsyncBody(cx, ts, &outertc, genFnNode);
        if (!body)
            return NULL;
        funtc = outertc;
        tc->flags |= TCF_FUN_HEAVYWEIGHT;
    }

    pn->pn_funAtom = objAtom;
    pn->pn_op = funAtom ? JSOP_NAMEDFUNOBJ : JSOP_ANONFUNOBJ;
    pn->pn_body = body;
    pn->pn_flags = funtc.flags & (TCF_FUN_FLAGS | TCF_HAS_DEFXMLNS);
    pn->pn_tryCount = funtc.tryCount;
    TREE_CONTEXT_FINISH(&funtc);
    return pn;
}

JSParseNode *
MakeStringNode(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc, JSAtom *atom);

/* RetroZilla (card 197): build a `void 0` expression node, used as the
   initializer of a field declared without one (class C { x; }). */
static JSParseNode *
ClassVoid0Node(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc)
{
    JSParseNode *num, *voidN;

    num = NewParseNode(cx, ts, PN_NULLARY, tc);
    voidN = NewParseNode(cx, ts, PN_UNARY, tc);
    if (!num || !voidN)
        return NULL;
    num->pn_type = TOK_NUMBER;
    num->pn_dval = 0;
    voidN->pn_type = TOK_UNARYOP;
    voidN->pn_op = JSOP_VOID;
    voidN->pn_kid = num;
    return voidN;
}

/* RetroZilla (card 197): splice the node chain head..tail (count nodes)
   into list after pos, or at the head of list when pos is NULL. */
static void
ClassSpliceList(JSParseNode *list, JSParseNode *pos,
                JSParseNode *head, JSParseNode *tail, uint32 count)
{
    JSParseNode *next;

    if (pos) {
        next = pos->pn_next;
        pos->pn_next = head;
        tail->pn_next = next;
        if (list->pn_tail == &pos->pn_next)
            list->pn_tail = &tail->pn_next;
    } else {
        tail->pn_next = list->pn_head;
        list->pn_head = head;
        if (list->pn_tail == &list->pn_head)
            list->pn_tail = &tail->pn_next;
    }
    list->pn_count += count;
}

/* RetroZilla (card 197): build a `this.<key> = init;` (or `this[key] =
   init;` for a computed key) statement node for one instance field whose
   recorded form is a TOK_ASSIGN node with the key in pn_left and the
   initializer (or NULL) in pn_right. */
static JSParseNode *
ClassInstanceFieldSemi(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
                       JSParseNode *field)
{
    JSParseNode *thisN, *lhs, *rhs, *assign, *semi;

    thisN = ClassThisNode(cx, ts, tc);
    if (!thisN)
        return NULL;
    if (field->pn_op == JSOP_SETELEM) {
        lhs = NewBinary(cx, TOK_LB, JSOP_SETELEM, thisN, field->pn_left, tc);
        if (!lhs)
            return NULL;
    } else {
        lhs = ClassDotNode(cx, ts, tc, thisN, field->pn_left->pn_atom);
        if (!lhs)
            return NULL;
        lhs->pn_op = JSOP_SETPROP;
    }
    rhs = field->pn_right;
    if (!rhs) {
        rhs = ClassVoid0Node(cx, ts, tc);
        if (!rhs)
            return NULL;
    }
    assign = NewBinary(cx, TOK_ASSIGN, JSOP_NOP, lhs, rhs, tc);
    semi = NewParseNode(cx, ts, PN_UNARY, tc);
    if (!assign || !semi)
        return NULL;
    semi->pn_type = TOK_SEMI;
    semi->pn_kid = assign;
    return semi;
}

/*
 * RetroZilla: ES2022 private class fields (#x), private methods (#m),
 * private accessors (get #g / set #g), and static {} initialization blocks.
 */
typedef enum PrivKind {
    PRIV_FIELD = 1,
    PRIV_METHOD = 2,
    PRIV_ACCESSOR = 3
} PrivKind;

typedef struct PrivMember {
    JSAtom *privAtom;
    JSAtom *varAtom;
    JSAtom *setAtom;
    JSParseNode *fnNode;
    JSParseNode *setFnNode;
    JSBool isStatic;
    PrivKind kind;
    JSBool hasGetter;
    JSBool hasSetter;
    struct PrivMember *next;
} PrivMember;

typedef struct PrivRef {
    JSAtom *privAtom;
    struct PrivRef *next;
} PrivRef;

typedef struct ClassPrivateScope {
    JSAtom *classAtom;
    JSAtom *brandAtom;
    JSAtom *helpersAtom;
    JSAtom *tmpAtom;
    JSAtom *oldAtom;
    JSBool needsBrand;
    JSBool needsTmps;
    PrivMember *members;
    PrivRef *refs;
    struct ClassPrivateScope *parent;
} ClassPrivateScope;

static ClassPrivateScope *gPrivateScopeTop = NULL;
static jsint gPrivCounter = 0;

JSBool
ClassInPrivateScope(void)
{
    return gPrivateScopeTop != NULL;
}

static PrivMember *
PrivFindMember(ClassPrivateScope *scope, JSAtom *atom)
{
    PrivMember *m;

    for (m = scope->members; m; m = m->next) {
        if (m->privAtom == atom)
            return m;
    }
    return NULL;
}

static JSBool
PrivAddRef(JSContext *cx, ClassPrivateScope *scope, JSAtom *atom)
{
    PrivRef *r;

    for (r = scope->refs; r; r = r->next) {
        if (r->privAtom == atom)
            return JS_TRUE;
    }
    r = (PrivRef *)JS_malloc(cx, sizeof(PrivRef));
    if (!r)
        return JS_FALSE;
    r->privAtom = atom;
    r->next = scope->refs;
    scope->refs = r;
    return JS_TRUE;
}

static void
PrivFreeScope(JSContext *cx, ClassPrivateScope *scope)
{
    PrivMember *m, *mn;
    PrivRef *r, *rn;

    for (m = scope->members; m; m = mn) {
        mn = m->next;
        JS_free(cx, m);
    }
    for (r = scope->refs; r; r = rn) {
        rn = r->next;
        JS_free(cx, r);
    }
    scope->members = NULL;
    scope->refs = NULL;
}

JSParseNode *
ParsePrivateMemberAccess(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
                         JSParseNode *obj, JSAtom *atom)
{
    JSParseNode *pn;

    if (!gPrivateScopeTop) {
        js_ReportCompileErrorNumber(cx, ts, JSREPORT_TS | JSREPORT_ERROR,
                                    JSMSG_SYNTAX_ERROR);
        return NULL;
    }
    if (!PrivAddRef(cx, gPrivateScopeTop, atom))
        return NULL;
    pn = NewParseNode(cx, ts, PN_NAME, tc);
    if (!pn)
        return NULL;
    pn->pn_type = TOK_PRIVATE_NAME;
    pn->pn_op = JSOP_GETPROP;
    pn->pn_expr = obj;
    pn->pn_atom = atom;
    pn->pn_slot = -1;
    pn->pn_attrs = 0;
    return pn;
}

JSParseNode *
ParsePrivateIn(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
               JSAtom *atom, JSParseNode *rhs)
{
    JSParseNode *lhs, *pn;

    if (!gPrivateScopeTop) {
        js_ReportCompileErrorNumber(cx, ts, JSREPORT_TS | JSREPORT_ERROR,
                                    JSMSG_SYNTAX_ERROR);
        return NULL;
    }
    if (!PrivAddRef(cx, gPrivateScopeTop, atom))
        return NULL;
    lhs = NewParseNode(cx, ts, PN_NAME, tc);
    if (!lhs)
        return NULL;
    lhs->pn_type = TOK_PRIVATE_NAME;
    lhs->pn_op = JSOP_NAME;
    lhs->pn_atom = atom;
    lhs->pn_expr = NULL;
    lhs->pn_slot = -1;
    lhs->pn_attrs = 0;
    pn = NewBinary(cx, TOK_IN, JSOP_IN, lhs, rhs, tc);
    return pn;
}

static JSBool
PrivEnsureScopeAtoms(JSContext *cx, ClassPrivateScope *scope)
{
    char buf[32];
    jsint id;

    if (scope->helpersAtom)
        return JS_TRUE;
    id = ++gPrivCounter;
    JS_snprintf(buf, sizeof buf, "$ph%d", (int)id);
    scope->helpersAtom = js_Atomize(cx, buf, strlen(buf), 0);
    JS_snprintf(buf, sizeof buf, "$pbr%d", (int)id);
    scope->brandAtom = js_Atomize(cx, buf, strlen(buf), 0);
    JS_snprintf(buf, sizeof buf, "$pt%d", (int)id);
    scope->tmpAtom = js_Atomize(cx, buf, strlen(buf), 0);
    JS_snprintf(buf, sizeof buf, "$po%d", (int)id);
    scope->oldAtom = js_Atomize(cx, buf, strlen(buf), 0);
    return scope->helpersAtom && scope->brandAtom &&
           scope->tmpAtom && scope->oldAtom;
}

static PrivMember *
PrivRegisterMember(JSContext *cx, JSTokenStream *ts, ClassPrivateScope *scope,
                   JSAtom *atom, JSBool isStatic, PrivKind kind,
                   PRInt32 accKind, JSParseNode *fnNode)
{
    PrivMember *m;
    char buf[48];
    jsint id;

    if (!PrivEnsureScopeAtoms(cx, scope))
        return NULL;
    m = PrivFindMember(scope, atom);
    if (m) {
        if (kind == PRIV_ACCESSOR && m->kind == PRIV_ACCESSOR &&
            m->isStatic == isStatic &&
            ((accKind == 1 && !m->hasGetter) ||
             (accKind == 2 && !m->hasSetter))) {
            id = ++gPrivCounter;
            if (accKind == 1) {
                JS_snprintf(buf, sizeof buf, "$pg%d", (int)id);
                m->varAtom = js_Atomize(cx, buf, strlen(buf), 0);
                m->fnNode = fnNode;
                m->hasGetter = JS_TRUE;
                if (!m->varAtom)
                    return NULL;
            } else {
                JS_snprintf(buf, sizeof buf, "$ps%d", (int)id);
                m->setAtom = js_Atomize(cx, buf, strlen(buf), 0);
                m->setFnNode = fnNode;
                m->hasSetter = JS_TRUE;
                if (!m->setAtom)
                    return NULL;
            }
            return m;
        }
        js_ReportCompileErrorNumber(cx, ts, JSREPORT_TS | JSREPORT_ERROR,
                                    JSMSG_BAD_PROP_ID);
        return NULL;
    }

    m = (PrivMember *)JS_malloc(cx, sizeof(PrivMember));
    if (!m)
        return NULL;
    memset(m, 0, sizeof(PrivMember));
    m->privAtom = atom;
    m->isStatic = isStatic;
    m->kind = kind;
    id = ++gPrivCounter;
    if (kind == PRIV_ACCESSOR && accKind == 2) {
        JS_snprintf(buf, sizeof buf, "$ps%d", (int)id);
        m->setAtom = js_Atomize(cx, buf, strlen(buf), 0);
        m->setFnNode = fnNode;
        m->hasSetter = JS_TRUE;
        if (!m->setAtom) {
            JS_free(cx, m);
            return NULL;
        }
    } else {
        JS_snprintf(buf, sizeof buf, "$pm%d", (int)id);
        m->varAtom = js_Atomize(cx, buf, strlen(buf), 0);
        m->fnNode = fnNode;
        if (kind == PRIV_ACCESSOR && accKind == 1)
            m->hasGetter = JS_TRUE;
        if (!m->varAtom) {
            JS_free(cx, m);
            return NULL;
        }
    }
    if (!isStatic && (kind == PRIV_METHOD || kind == PRIV_ACCESSOR))
        scope->needsBrand = JS_TRUE;
    m->next = scope->members;
    scope->members = m;
    return m;
}

static JSParseNode *
PrivHelperCall(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
               ClassPrivateScope *scope, const char *methodName,
               JSParseNode *arg1, JSParseNode *arg2, JSParseNode *arg3)
{
    JSAtom *mAtom;
    JSParseNode *hNode, *dot, *callN;

    mAtom = js_Atomize(cx, methodName, strlen(methodName), 0);
    if (!mAtom)
        return NULL;
    hNode = ClassNameNode(cx, ts, tc, scope->helpersAtom, JSOP_NAME);
    if (!hNode)
        return NULL;
    dot = ClassDotNode(cx, ts, tc, hNode, mAtom);
    callN = NewParseNode(cx, ts, PN_LIST, tc);
    if (!dot || !callN)
        return NULL;
    callN->pn_type = TOK_LP;
    callN->pn_op = JSOP_CALL;
    PN_INIT_LIST_1(callN, dot);
    if (arg1)
        PN_APPEND(callN, arg1);
    if (arg2)
        PN_APPEND(callN, arg2);
    if (arg3)
        PN_APPEND(callN, arg3);
    return callN;
}

static JSParseNode *
PrivBrandCheckExpr(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
                   ClassPrivateScope *scope, PrivMember *m, JSParseNode *obj)
{
    if (m->isStatic) {
        JSParseNode *clsN = ClassNameNode(cx, ts, tc, scope->classAtom, JSOP_NAME);
        if (!clsN)
            return NULL;
        return PrivHelperCall(cx, ts, tc, scope, "st", obj, clsN, NULL);
    } else {
        JSParseNode *brN = ClassNameNode(cx, ts, tc, scope->brandAtom, JSOP_NAME);
        if (!brN)
            return NULL;
        return PrivHelperCall(cx, ts, tc, scope, "b", brN, obj, NULL);
    }
}

static JSParseNode *
PrivBuildRead(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
              ClassPrivateScope *scope, PrivMember *m, JSParseNode *obj)
{
    JSParseNode *chk, *varN, *comma;

    if (m->kind == PRIV_FIELD && !m->isStatic) {
        varN = ClassNameNode(cx, ts, tc, m->varAtom, JSOP_NAME);
        if (!varN)
            return NULL;
        return PrivHelperCall(cx, ts, tc, scope, "g", varN, obj, NULL);
    }
    chk = PrivBrandCheckExpr(cx, ts, tc, scope, m, obj);
    if (!chk)
        return NULL;
    if (m->kind == PRIV_FIELD && m->isStatic) {
        varN = ClassNameNode(cx, ts, tc, m->varAtom, JSOP_NAME);
        if (!varN)
            return NULL;
        comma = NewParseNode(cx, ts, PN_LIST, tc);
        if (!comma)
            return NULL;
        comma->pn_type = TOK_COMMA;
        PN_INIT_LIST_1(comma, chk);
        PN_APPEND(comma, varN);
        return comma;
    }
    if (m->kind == PRIV_METHOD) {
        varN = ClassNameNode(cx, ts, tc, m->varAtom, JSOP_NAME);
        if (!varN)
            return NULL;
        comma = NewParseNode(cx, ts, PN_LIST, tc);
        if (!comma)
            return NULL;
        comma->pn_type = TOK_COMMA;
        PN_INIT_LIST_1(comma, chk);
        PN_APPEND(comma, varN);
        return comma;
    }
    /* PRIV_ACCESSOR */
    if (!m->hasGetter) {
        JSAtom *errAtom = js_Atomize(cx, "err", 3, 0);
        if (!errAtom)
            return NULL;
        return PrivHelperCall(cx, ts, tc, scope, "err", chk, NULL, NULL);
    }
    {
        JSAtom *callAtom = js_Atomize(cx, "call", 4, 0);
        JSParseNode *fnN, *dot, *callN;
        if (!callAtom)
            return NULL;
        fnN = ClassNameNode(cx, ts, tc, m->varAtom, JSOP_NAME);
        if (!fnN)
            return NULL;
        dot = ClassDotNode(cx, ts, tc, fnN, callAtom);
        callN = NewParseNode(cx, ts, PN_LIST, tc);
        if (!dot || !callN)
            return NULL;
        callN->pn_type = TOK_LP;
        callN->pn_op = JSOP_CALL;
        PN_INIT_LIST_1(callN, dot);
        PN_APPEND(callN, chk);
        return callN;
    }
}

static JSParseNode *
PrivBuildWrite(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
               ClassPrivateScope *scope, PrivMember *m, JSParseNode *obj,
               JSParseNode *rhs)
{
    JSParseNode *chk, *varN, *assign, *comma;

    if (m->kind == PRIV_FIELD && !m->isStatic) {
        varN = ClassNameNode(cx, ts, tc, m->varAtom, JSOP_NAME);
        if (!varN)
            return NULL;
        return PrivHelperCall(cx, ts, tc, scope, "s", varN, obj, rhs);
    }
    chk = PrivBrandCheckExpr(cx, ts, tc, scope, m, obj);
    if (!chk)
        return NULL;
    if (m->kind == PRIV_FIELD && m->isStatic) {
        varN = ClassNameNode(cx, ts, tc, m->varAtom, JSOP_SETNAME);
        if (!varN)
            return NULL;
        assign = NewBinary(cx, TOK_ASSIGN, JSOP_NOP, varN, rhs, tc);
        comma = NewParseNode(cx, ts, PN_LIST, tc);
        if (!assign || !comma)
            return NULL;
        comma->pn_type = TOK_COMMA;
        PN_INIT_LIST_1(comma, chk);
        PN_APPEND(comma, assign);
        return comma;
    }
    if (m->kind == PRIV_METHOD || !m->hasSetter)
        return PrivHelperCall(cx, ts, tc, scope, "err", chk, rhs, NULL);

    /* PRIV_ACCESSOR with setter */
    {
        JSAtom *callAtom = js_Atomize(cx, "call", 4, 0);
        JSParseNode *fnN, *dot, *callN;
        if (!callAtom)
            return NULL;
        fnN = ClassNameNode(cx, ts, tc, m->setAtom, JSOP_NAME);
        if (!fnN)
            return NULL;
        dot = ClassDotNode(cx, ts, tc, fnN, callAtom);
        callN = NewParseNode(cx, ts, PN_LIST, tc);
        if (!dot || !callN)
            return NULL;
        callN->pn_type = TOK_LP;
        callN->pn_op = JSOP_CALL;
        PN_INIT_LIST_1(callN, dot);
        PN_APPEND(callN, chk);
        PN_APPEND(callN, rhs);
        return callN;
    }
}

static JSTokenType
PrivTokenTypeForAssignOp(JSOp op)
{
    switch (op) {
      case JSOP_ADD:    return TOK_PLUS;
      case JSOP_SUB:    return TOK_MINUS;
      case JSOP_MUL:    return TOK_STAR;
      case JSOP_DIV:
      case JSOP_MOD:    return TOK_DIVOP;
      case JSOP_LSH:
      case JSOP_RSH:
      case JSOP_URSH:   return TOK_SHOP;
      case JSOP_BITOR:  return TOK_BITOR;
      case JSOP_BITXOR: return TOK_BITXOR;
      case JSOP_BITAND: return TOK_BITAND;
      default:          return TOK_PLUS;
    }
}

static JSBool
RewritePrivateTree(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
                   ClassPrivateScope *scope, JSParseNode **pnp);

static JSBool
RewritePrivateNode(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
                   ClassPrivateScope *scope, JSParseNode **pnp)
{
    JSParseNode *pn = *pnp;
    PrivMember *m;

    /* 1. Method call: obj.#m(args...) */
    if (pn->pn_type == TOK_LP && pn->pn_op == JSOP_CALL &&
        pn->pn_head && pn->pn_head->pn_type == TOK_PRIVATE_NAME) {
        JSParseNode *callee = pn->pn_head;
        m = PrivFindMember(scope, callee->pn_atom);
        if (m && m->kind == PRIV_METHOD) {
            JSAtom *callAtom = js_Atomize(cx, "call", 4, 0);
            JSParseNode *obj, *chk, *fnN, *dot, *arg, *nextArg;
            if (!callAtom)
                return JS_FALSE;
            obj = callee->pn_expr;
            if (!RewritePrivateTree(cx, ts, tc, scope, &obj))
                return JS_FALSE;
            chk = PrivBrandCheckExpr(cx, ts, tc, scope, m, obj);
            fnN = ClassNameNode(cx, ts, tc, m->varAtom, JSOP_NAME);
            if (!chk || !fnN)
                return JS_FALSE;
            dot = ClassDotNode(cx, ts, tc, fnN, callAtom);
            if (!dot)
                return JS_FALSE;
            arg = callee->pn_next;
            PN_INIT_LIST_1(pn, dot);
            PN_APPEND(pn, chk);
            for (; arg; arg = nextArg) {
                nextArg = arg->pn_next;
                arg->pn_next = NULL;
                if (!RewritePrivateTree(cx, ts, tc, scope, &arg))
                    return JS_FALSE;
                PN_APPEND(pn, arg);
            }
            return JS_TRUE;
        }
    }

    /* 2. Ergonomic brand check: #x in obj */
    if (pn->pn_type == TOK_IN && pn->pn_left &&
        pn->pn_left->pn_type == TOK_PRIVATE_NAME) {
        m = PrivFindMember(scope, pn->pn_left->pn_atom);
        if (m) {
            JSParseNode *rhs = pn->pn_right;
            JSParseNode *res;
            if (!RewritePrivateTree(cx, ts, tc, scope, &rhs))
                return JS_FALSE;
            if (m->isStatic) {
                JSParseNode *clsN = ClassNameNode(cx, ts, tc, scope->classAtom,
                                                  JSOP_NAME);
                if (!clsN)
                    return JS_FALSE;
                res = PrivHelperCall(cx, ts, tc, scope, "is", rhs, clsN, NULL);
            } else {
                JSAtom *mapAtom = (m->kind == PRIV_FIELD) ? m->varAtom
                                                          : scope->brandAtom;
                JSParseNode *mapN = ClassNameNode(cx, ts, tc, mapAtom, JSOP_NAME);
                if (!mapN)
                    return JS_FALSE;
                res = PrivHelperCall(cx, ts, tc, scope, "i", mapN, rhs, NULL);
            }
            if (!res)
                return JS_FALSE;
            *pnp = res;
            return JS_TRUE;
        }
    }

    /* 3. Assignment: obj.#x = val or obj.#x += val */
    if (pn->pn_type == TOK_ASSIGN && pn->pn_left &&
        pn->pn_left->pn_type == TOK_PRIVATE_NAME) {
        m = PrivFindMember(scope, pn->pn_left->pn_atom);
        if (m) {
            JSParseNode *obj = pn->pn_left->pn_expr;
            JSParseNode *rhs = pn->pn_right;
            JSParseNode *res;
            if (!RewritePrivateTree(cx, ts, tc, scope, &obj) ||
                !RewritePrivateTree(cx, ts, tc, scope, &rhs))
                return JS_FALSE;
            if (pn->pn_op == JSOP_NOP) {
                res = PrivBuildWrite(cx, ts, tc, scope, m, obj, rhs);
                if (!res)
                    return JS_FALSE;
                *pnp = res;
                return JS_TRUE;
            } else {
                /* Compound assignment: ($pt = obj, write($pt, read($pt) op rhs)) */
                JSParseNode *setTmp, *getTmp1, *getTmp2, *rd, *bin, *wr, *comma;
                scope->needsTmps = JS_TRUE;
                setTmp = NewBinary(cx, TOK_ASSIGN, JSOP_NOP,
                                   ClassNameNode(cx, ts, tc, scope->tmpAtom, JSOP_SETNAME),
                                   obj, tc);
                getTmp1 = ClassNameNode(cx, ts, tc, scope->tmpAtom, JSOP_NAME);
                getTmp2 = ClassNameNode(cx, ts, tc, scope->tmpAtom, JSOP_NAME);
                if (!setTmp || !getTmp1 || !getTmp2)
                    return JS_FALSE;
                rd = PrivBuildRead(cx, ts, tc, scope, m, getTmp1);
                if (!rd)
                    return JS_FALSE;
                bin = NewBinary(cx, PrivTokenTypeForAssignOp(pn->pn_op),
                                pn->pn_op, rd, rhs, tc);
                if (!bin)
                    return JS_FALSE;
                wr = PrivBuildWrite(cx, ts, tc, scope, m, getTmp2, bin);
                comma = NewParseNode(cx, ts, PN_LIST, tc);
                if (!wr || !comma)
                    return JS_FALSE;
                comma->pn_type = TOK_COMMA;
                PN_INIT_LIST_1(comma, setTmp);
                PN_APPEND(comma, wr);
                *pnp = comma;
                return JS_TRUE;
            }
        }
    }

    /* 4. Increment / Decrement: ++obj.#x, obj.#x++, --obj.#x, obj.#x-- */
    if ((pn->pn_type == TOK_INC || pn->pn_type == TOK_DEC) &&
        pn->pn_kid && pn->pn_kid->pn_type == TOK_PRIVATE_NAME) {
        m = PrivFindMember(scope, pn->pn_kid->pn_atom);
        if (m) {
            JSBool isInc = (pn->pn_type == TOK_INC);
            JSBool isPost = (pn->pn_op == JSOP_PROPINC ||
                             pn->pn_op == JSOP_PROPDEC);
            JSParseNode *obj = pn->pn_kid->pn_expr;
            JSParseNode *setTmp, *getTmp1, *getTmp2, *rd, *setOld;
            JSParseNode *num1, *addN, *wr, *comma, *retOld;

            if (!RewritePrivateTree(cx, ts, tc, scope, &obj))
                return JS_FALSE;
            scope->needsTmps = JS_TRUE;
            setTmp = NewBinary(cx, TOK_ASSIGN, JSOP_NOP,
                               ClassNameNode(cx, ts, tc, scope->tmpAtom, JSOP_SETNAME),
                               obj, tc);
            getTmp1 = ClassNameNode(cx, ts, tc, scope->tmpAtom, JSOP_NAME);
            getTmp2 = ClassNameNode(cx, ts, tc, scope->tmpAtom, JSOP_NAME);
            if (!setTmp || !getTmp1 || !getTmp2)
                return JS_FALSE;
            rd = PrivBuildRead(cx, ts, tc, scope, m, getTmp1);
            if (!rd)
                return JS_FALSE;
            setOld = NewBinary(cx, TOK_ASSIGN, JSOP_NOP,
                               ClassNameNode(cx, ts, tc, scope->oldAtom, JSOP_SETNAME),
                               rd, tc);
            num1 = NewParseNode(cx, ts, PN_NULLARY, tc);
            if (!setOld || !num1)
                return JS_FALSE;
            num1->pn_type = TOK_NUMBER;
            num1->pn_op = JSOP_NUMBER;
            num1->pn_dval = 1;
            addN = NewBinary(cx, isInc ? TOK_PLUS : TOK_MINUS,
                             isInc ? JSOP_ADD : JSOP_SUB,
                             ClassNameNode(cx, ts, tc, scope->oldAtom, JSOP_NAME),
                             num1, tc);
            if (!addN)
                return JS_FALSE;
            wr = PrivBuildWrite(cx, ts, tc, scope, m, getTmp2, addN);
            comma = NewParseNode(cx, ts, PN_LIST, tc);
            if (!wr || !comma)
                return JS_FALSE;
            comma->pn_type = TOK_COMMA;
            PN_INIT_LIST_1(comma, setTmp);
            PN_APPEND(comma, setOld);
            PN_APPEND(comma, wr);
            if (isPost) {
                retOld = ClassNameNode(cx, ts, tc, scope->oldAtom, JSOP_NAME);
                if (!retOld)
                    return JS_FALSE;
                PN_APPEND(comma, retOld);
            }
            *pnp = comma;
            return JS_TRUE;
        }
    }

    /* 5. Bare read: obj.#x */
    if (pn->pn_type == TOK_PRIVATE_NAME) {
        m = PrivFindMember(scope, pn->pn_atom);
        if (m) {
            JSParseNode *obj = pn->pn_expr;
            JSParseNode *res;
            if (!RewritePrivateTree(cx, ts, tc, scope, &obj))
                return JS_FALSE;
            res = PrivBuildRead(cx, ts, tc, scope, m, obj);
            if (!res)
                return JS_FALSE;
            *pnp = res;
            return JS_TRUE;
        }
    }

    return JS_TRUE;
}

static JSBool
RewritePrivateTree(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
                   ClassPrivateScope *scope, JSParseNode **pnp)
{
    JSParseNode *pn = *pnp;
    JSParseNode *k;

    if (!pn)
        return JS_TRUE;
    if (!RewritePrivateNode(cx, ts, tc, scope, pnp))
        return JS_FALSE;
    pn = *pnp;
    switch (pn->pn_arity) {
      case PN_FUNC:
        return RewritePrivateTree(cx, ts, tc, scope, &pn->pn_body);
      case PN_LIST:
        for (k = pn->pn_head; k; k = k->pn_next) {
            JSParseNode *kp = k;
            if (!RewritePrivateTree(cx, ts, tc, scope, &kp))
                return JS_FALSE;
            /* Note: RewritePrivateNode may replace kp in-place only if we
               relink; however, list elements are statements/exprs.  If kp
               changed, relink it in the list. */
            if (kp != k) {
                if (pn->pn_head == k) {
                    kp->pn_next = k->pn_next;
                    pn->pn_head = kp;
                    if (pn->pn_tail == &k->pn_next)
                        pn->pn_tail = &kp->pn_next;
                } else {
                    JSParseNode *prev = pn->pn_head;
                    while (prev && prev->pn_next != k)
                        prev = prev->pn_next;
                    if (prev) {
                        kp->pn_next = k->pn_next;
                        prev->pn_next = kp;
                        if (pn->pn_tail == &k->pn_next)
                            pn->pn_tail = &kp->pn_next;
                    }
                }
                k = kp;
            }
        }
        break;
      case PN_TERNARY:
        if (!RewritePrivateTree(cx, ts, tc, scope, &pn->pn_kid1) ||
            !RewritePrivateTree(cx, ts, tc, scope, &pn->pn_kid2) ||
            !RewritePrivateTree(cx, ts, tc, scope, &pn->pn_kid3))
            return JS_FALSE;
        break;
      case PN_BINARY:
        if (!RewritePrivateTree(cx, ts, tc, scope, &pn->pn_left) ||
            !RewritePrivateTree(cx, ts, tc, scope, &pn->pn_right))
            return JS_FALSE;
        break;
      case PN_UNARY:
        if (!RewritePrivateTree(cx, ts, tc, scope, &pn->pn_kid))
            return JS_FALSE;
        break;
      case PN_NAME:
        if (!RewritePrivateTree(cx, ts, tc, scope, &pn->pn_expr))
            return JS_FALSE;
        break;
      default:
        break;
    }
    return JS_TRUE;
}

static JSParseNode *
ParseStaticBlockFn(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc)
{
    JSFunction *fun;
    JSAtom *objAtom;
    JSTreeContext funtc;
    JSParseNode *pn, *body;

    fun = js_NewFunction(cx, NULL, NULL, 0, JSFUN_LAMBDA, cx->fp->varobj, NULL);
    if (!fun)
        return NULL;
    objAtom = js_AtomizeObject(cx, fun->object, 0);
    if (!objAtom)
        return NULL;
    TREE_CONTEXT_INIT(&funtc);
    funtc.nodeList = tc->nodeList;
    tc->nodeList = NULL;
    body = FunctionBody(cx, ts, fun, &funtc);
    tc->nodeList = funtc.nodeList;
    funtc.nodeList = NULL;
    if (!body) {
        TREE_CONTEXT_FINISH(&funtc);
        return NULL;
    }
    if (js_GetToken(cx, ts) != TOK_RC) {
        TREE_CONTEXT_FINISH(&funtc);
        js_ReportCompileErrorNumber(cx, ts, JSREPORT_TS | JSREPORT_ERROR,
                                    JSMSG_CURLY_AFTER_BODY);
        return NULL;
    }
    fun->flags |= JSFUN_INTERPRETED | JSFUN_HEAVYWEIGHT;
    pn = NewParseNode(cx, ts, PN_FUNC, tc);
    if (!pn) {
        TREE_CONTEXT_FINISH(&funtc);
        return NULL;
    }
    pn->pn_type = TOK_FUNCTION;
    pn->pn_op = JSOP_ANONFUNOBJ;
    pn->pn_funAtom = objAtom;
    pn->pn_body = body;
    pn->pn_flags = (funtc.flags & (TCF_FUN_FLAGS | TCF_HAS_DEFXMLNS)) |
                   TCF_FUN_HEAVYWEIGHT;
    pn->pn_tryCount = funtc.tryCount;
    TREE_CONTEXT_FINISH(&funtc);
    return pn;
}

static JSParseNode *
BindFunLocalVar(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
                JSFunction *fun, JSAtom *atom, JSParseNode *init)
{
    BindData data;
    JSParseNode *nameNode, *varPn;

    data.pn = NULL;
    data.ts = ts;
    data.obj = fun->object;
    data.op = JSOP_DEFVAR;
    data.binder = BindVarOrConst;
    data.u.var.fun = fun;
    data.u.var.clasp = &js_FunctionClass;
    data.u.var.getter = js_GetLocalVariable;
    data.u.var.setter = js_SetLocalVariable;
    data.u.var.attrs = JSPROP_PERMANENT;
    if (!data.binder(cx, &data, atom, tc))
        return NULL;
    nameNode = NewParseNode(cx, ts, PN_NAME, tc);
    varPn = NewParseNode(cx, ts, PN_LIST, tc);
    if (!nameNode || !varPn)
        return NULL;
    nameNode->pn_type = TOK_NAME;
    nameNode->pn_op = init ? JSOP_SETNAME : JSOP_NAME;
    nameNode->pn_atom = atom;
    nameNode->pn_expr = init;
    nameNode->pn_slot = -1;
    nameNode->pn_attrs = JSPROP_PERMANENT;
    varPn->pn_type = TOK_VAR;
    varPn->pn_op = JSOP_DEFVAR;
    varPn->pn_extra |= PNX_POPVAR;
    PN_INIT_LIST_1(varPn, nameNode);
    return varPn;
}

static JSParseNode *
MakePrivNewCall(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
                const char *ctorName)
{
    JSAtom *atom = js_Atomize(cx, ctorName, strlen(ctorName), 0);
    JSParseNode *fnN, *newN;

    if (!atom)
        return NULL;
    fnN = ClassNameNode(cx, ts, tc, atom, JSOP_NAME);
    newN = NewParseNode(cx, ts, PN_LIST, tc);
    if (!fnN || !newN)
        return NULL;
    newN->pn_type = TOK_NEW;
    newN->pn_op = JSOP_NEW;
    PN_INIT_LIST_1(newN, fnN);
    return newN;
}

static JSParseNode *
MakePrivHelpersInit(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc)
{
    static const char kPrivHelperSrc[] =
        "return {"
        "  g: function(m, o) {"
        "    if (!m.has(o)) throw new TypeError('Cannot read private member');"
        "    return m.get(o);"
        "  },"
        "  s: function(m, o, v) {"
        "    if (!m.has(o)) throw new TypeError('Cannot write private member');"
        "    m.set(o, v);"
        "    return v;"
        "  },"
        "  b: function(b, o) {"
        "    if (!b.has(o)) throw new TypeError('Cannot read private member');"
        "    return o;"
        "  },"
        "  st: function(o, c) {"
        "    if (o !== c) throw new TypeError('Cannot access private member');"
        "    return o;"
        "  },"
        "  i: function(m, o) {"
        "    if ((typeof o !== 'object' || o === null) && typeof o !== 'function')"
        "      throw new TypeError('Invalid in operand');"
        "    return m.has(o);"
        "  },"
        "  is: function(o, c) {"
        "    if ((typeof o !== 'object' || o === null) && typeof o !== 'function')"
        "      throw new TypeError('Invalid in operand');"
        "    return o === c;"
        "  },"
        "  err: function() {"
        "    throw new TypeError('Invalid private member access');"
        "  }"
        "};";
    JSFunction *hFun;
    JSAtom *hAtom;
    JSObject *varobj;
    JSParseNode *fnNode, *callN;

    varobj = cx->fp ? cx->fp->varobj : NULL;
    hFun = JS_CompileFunction(cx, varobj, NULL, 0, NULL,
                              kPrivHelperSrc, strlen(kPrivHelperSrc),
                              "privhelper", 1);
    if (!hFun)
        return NULL;
    hAtom = js_AtomizeObject(cx, JS_GetFunctionObject(hFun), 0);
    fnNode = NewParseNode(cx, ts, PN_NULLARY, tc);
    callN = NewParseNode(cx, ts, PN_LIST, tc);
    if (!hAtom || !fnNode || !callN)
        return NULL;
    fnNode->pn_type = TOK_OBJECT;
    fnNode->pn_op = JSOP_OBJECT;
    fnNode->pn_atom = hAtom;
    callN->pn_type = TOK_LP;
    callN->pn_op = JSOP_CALL;
    PN_INIT_LIST_1(callN, fnNode);
    return callN;
}

static JSParseNode *
ParseClassImpl(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
               JSBool exprContext, JSAtom *nameAtom, JSParseNode *superExpr,
               ClassPrivateScope *privScope)
{
    JSAtom *staticAtom, *ctorAtom, *superAtom, *prototypeAtom;
    JSAtom *protoAtom, *callAtom, *applyAtom, *argumentsAtom;
    JSAtom *getAtom, *setAtom, *defGetterAtom, *defSetterAtom, *asyncAtom;
    JSAtom *privCtorAtom;
    JSParseNode *members, *block, *ctorFn, *ctorImplFn;
    JSParseNode *instFields, *staticFields;
    JSTokenType tt;
    JSBool isStatic, isCtor, ctorArrowUsed;
    PRInt32 accKind;
    jsint ctorThisSlot, ctorSupSlot;

    staticAtom = js_Atomize(cx, "static", 6, 0);
    ctorAtom = js_Atomize(cx, "constructor", 11, 0);
    privCtorAtom = js_Atomize(cx, "#constructor", 12, 0);
    superAtom = js_Atomize(cx, "super", 5, 0);
    prototypeAtom = js_Atomize(cx, "prototype", 9, 0);
    protoAtom = cx->runtime->atomState.protoAtom;
    callAtom = js_Atomize(cx, "call", 4, 0);
    applyAtom = js_Atomize(cx, "apply", 5, 0);
    argumentsAtom = js_Atomize(cx, "arguments", 9, 0);
    getAtom = js_Atomize(cx, "get", 3, 0);
    setAtom = js_Atomize(cx, "set", 3, 0);
    defGetterAtom = js_Atomize(cx, "__defineGetter__", 16, 0);
    defSetterAtom = js_Atomize(cx, "__defineSetter__", 16, 0);
    asyncAtom = js_Atomize(cx, "async", 5, 0);
    if (!staticAtom || !ctorAtom || !privCtorAtom || !superAtom ||
        !prototypeAtom || !callAtom || !applyAtom || !argumentsAtom ||
        !getAtom || !setAtom || !defGetterAtom || !defSetterAtom ||
        !asyncAtom)
        return NULL;

    ctorThisSlot = -1;
    ctorSupSlot = -1;
    MUST_MATCH_TOKEN(TOK_LC, JSMSG_CURLY_BEFORE_BODY);

    members = NewParseNode(cx, ts, PN_LIST, tc);
    if (!members)
        return NULL;
    members->pn_type = TOK_LC;
    PN_INIT_LIST(members);
    ctorFn = NULL;
    ctorImplFn = NULL;
    ctorArrowUsed = JS_FALSE;
    instFields = NULL;
    staticFields = NULL;

    for (;;) {
        JSAtom *methodAtom;
        JSParseNode *methodFn, *innerBody, *nameNode, *base, *lhs, *assign, *semi;
        JSParseNode *nameExpr;
        JSBool isGenerator, isAsync, isPrivate;

        nameExpr = NULL;
        innerBody = NULL;
        isGenerator = JS_FALSE;
        isAsync = JS_FALSE;
        isPrivate = JS_FALSE;
        tt = js_GetToken(cx, ts);
        if (tt == TOK_RC)
            break;
        if (tt == TOK_SEMI)
            continue;
        if (tt == TOK_ERROR)
            return NULL;
        isStatic = JS_FALSE;
        if (tt == TOK_NAME && CURRENT_TOKEN(ts).t_atom == staticAtom) {
            isStatic = JS_TRUE;
            tt = js_GetToken(cx, ts);
            if (tt == TOK_ERROR)
                return NULL;
            /* ES2022 static initialization block: static { ... } */
            if (tt == TOK_LC) {
                JSParseNode *sfn, *sbNode;

                sfn = ParseStaticBlockFn(cx, ts, tc);
                if (!sfn)
                    return NULL;
                sbNode = NewParseNode(cx, ts, PN_UNARY, tc);
                if (!sbNode)
                    return NULL;
                sbNode->pn_type = TOK_LC;
                sbNode->pn_op = JSOP_CALL;
                sbNode->pn_kid = sfn;
                if (!staticFields) {
                    staticFields = NewParseNode(cx, ts, PN_LIST, tc);
                    if (!staticFields)
                        return NULL;
                    staticFields->pn_type = TOK_LC;
                    PN_INIT_LIST(staticFields);
                }
                PN_APPEND(staticFields, sbNode);
                continue;
            }
        }
        /* Class async method: async m() {}, static async m() {},
           async [k]() {}, while keeping async() {} / async = 1 as plain
           members named "async". */
        if (tt == TOK_NAME && CURRENT_TOKEN(ts).t_atom == asyncAtom) {
            JSTokenType ptt;

            ts->flags |= TSF_KEYWORD_IS_NAME;
            ptt = js_PeekToken(cx, ts);
            ts->flags &= ~TSF_KEYWORD_IS_NAME;
            if (ptt == TOK_NAME || ptt == TOK_STRING || ptt == TOK_LB ||
                ptt == TOK_PRIVATE_NAME
#if JS_HAS_GENERATORS
                || ptt == TOK_STAR
#endif
                ) {
                isAsync = JS_TRUE;
                ts->flags |= TSF_KEYWORD_IS_NAME;
                tt = js_GetToken(cx, ts);
                ts->flags &= ~TSF_KEYWORD_IS_NAME;
                if (tt == TOK_ERROR)
                    return NULL;
            }
        }
#if JS_HAS_GENERATORS
        if (tt == TOK_STAR) {
            isGenerator = JS_TRUE;
            ts->flags |= TSF_KEYWORD_IS_NAME;
            tt = js_GetToken(cx, ts);
            ts->flags &= ~TSF_KEYWORD_IS_NAME;
            if (tt == TOK_ERROR)
                return NULL;
        }
#endif
        /* RetroZilla (card 160): computed member name, e.g.
           class C { [sym]() {} static [key]() {} }. */
        if (tt == TOK_LB) {
            nameExpr = AssignExpr(cx, ts, tc);
            if (!nameExpr)
                return NULL;
            MUST_MATCH_TOKEN(TOK_RB, JSMSG_BRACKET_IN_INDEX);
            methodAtom = NULL;
        } else if (tt == TOK_PRIVATE_NAME) {
            isPrivate = JS_TRUE;
            methodAtom = CURRENT_TOKEN(ts).t_atom;
            if (methodAtom == privCtorAtom) {
                js_ReportCompileErrorNumber(cx, ts, JSREPORT_TS | JSREPORT_ERROR,
                                            JSMSG_BAD_PROP_ID);
                return NULL;
            }
        } else {
            if (tt != TOK_NAME && tt != TOK_STRING) {
                js_ReportCompileErrorNumber(cx, ts, JSREPORT_TS | JSREPORT_ERROR,
                                            JSMSG_BAD_PROP_ID);
                return NULL;
            }
            methodAtom = CURRENT_TOKEN(ts).t_atom;
        }
        accKind = 0;
        if (!isGenerator && !isAsync && !isPrivate && tt == TOK_NAME &&
            (methodAtom == getAtom || methodAtom == setAtom) &&
            js_PeekToken(cx, ts) != TOK_LP) {
            JSTokenType ptt;

            accKind = (methodAtom == getAtom) ? 1 : 2;
            ts->flags |= TSF_KEYWORD_IS_NAME;
            ptt = js_PeekToken(cx, ts);
            ts->flags &= ~TSF_KEYWORD_IS_NAME;
            /* RetroZilla (card 160): computed accessor name, e.g.
               class C { get [k]() {} set [k](v) {} }. */
            if (ptt == TOK_LB) {
                js_GetToken(cx, ts);
                nameExpr = AssignExpr(cx, ts, tc);
                if (!nameExpr)
                    return NULL;
                MUST_MATCH_TOKEN(TOK_RB, JSMSG_BRACKET_IN_INDEX);
                methodAtom = NULL;
            } else {
                ts->flags |= TSF_KEYWORD_IS_NAME;
                tt = js_GetToken(cx, ts);
                ts->flags &= ~TSF_KEYWORD_IS_NAME;
                if (tt == TOK_PRIVATE_NAME) {
                    isPrivate = JS_TRUE;
                    methodAtom = CURRENT_TOKEN(ts).t_atom;
                    if (methodAtom == privCtorAtom) {
                        js_ReportCompileErrorNumber(cx, ts,
                                                    JSREPORT_TS | JSREPORT_ERROR,
                                                    JSMSG_BAD_PROP_ID);
                        return NULL;
                    }
                } else if (tt != TOK_NAME && tt != TOK_STRING) {
                    js_ReportCompileErrorNumber(cx, ts, JSREPORT_TS | JSREPORT_ERROR,
                                                JSMSG_BAD_PROP_ID);
                    return NULL;
                } else {
                    methodAtom = CURRENT_TOKEN(ts).t_atom;
                }
            }
        }
        /*
         * RetroZilla (card 197): ES2022 class field -- a member name that
         * is not followed by '(' is a field declaration, not a method:
         *     x = 1;  x;  static y = 2;  [key] = 3;
         * The initializer is recorded and desugared later: instance fields
         * become constructor prologue assignments (immediately after
         * super() for derived classes), static fields become assignments
         * on the class object after the class definition.
         */
        {
            JSTokenType ftt = (!isGenerator && !isAsync && accKind == 0)
                              ? js_PeekToken(cx, ts) : TOK_ERROR;
            if (ftt == TOK_ASSIGN || ftt == TOK_SEMI || ftt == TOK_RC) {
            JSParseNode *init, *field, **listp;

            if (js_MatchToken(cx, ts, TOK_ASSIGN)) {
                init = AssignExpr(cx, ts, tc);
                if (!init)
                    return NULL;
            } else {
                init = NULL;
            }
            (void) js_MatchToken(cx, ts, TOK_SEMI);

            field = NewParseNode(cx, ts, PN_BINARY, tc);
            if (!field)
                return NULL;
            if (isPrivate) {
                PrivMember *pm = PrivRegisterMember(cx, ts, privScope,
                                                    methodAtom, isStatic,
                                                    PRIV_FIELD, 0, NULL);
                if (!pm)
                    return NULL;
                field->pn_type = TOK_PRIVATE_NAME;
                field->pn_op = JSOP_NOP;
                field->pn_left = ClassNameNode(cx, ts, tc, pm->varAtom, JSOP_NAME);
            } else {
                field->pn_type = TOK_ASSIGN;
                /* JSOP_SETELEM marks a computed key ([expr] = v); JSOP_NOP
                   marks a plain name key. */
                field->pn_op = nameExpr ? JSOP_SETELEM : JSOP_NOP;
                field->pn_left = nameExpr ? nameExpr
                              : ClassNameNode(cx, ts, tc, methodAtom, JSOP_NAME);
            }
            if (!field->pn_left)
                return NULL;
            field->pn_right = init;

            listp = isStatic ? &staticFields : &instFields;
            if (!*listp) {
                *listp = NewParseNode(cx, ts, PN_LIST, tc);
                if (!*listp)
                    return NULL;
                (*listp)->pn_type = TOK_LC;
                PN_INIT_LIST(*listp);
            }
            PN_APPEND(*listp, field);
            continue;
            }
        }
        if (!isStatic && (isGenerator || isAsync) && !nameExpr &&
            methodAtom == ctorAtom) {
            js_ReportCompileErrorNumber(cx, ts, JSREPORT_TS | JSREPORT_ERROR,
                                        JSMSG_BAD_PROP_ID);
            return NULL;
        }
        isCtor = (!isStatic && !isGenerator && !isAsync && !accKind &&
                  !nameExpr && methodAtom == ctorAtom);
        methodFn = ParseMethodFunction(cx, ts, tc, methodAtom, isGenerator,
                                       isAsync, &innerBody);
        if (!methodFn)
            return NULL;
        if (superExpr) {
            jsint rwThisSlot = -1, rwSupSlot = -1;
            JSBool arrowUsed = JS_FALSE;

            if (isCtor) {
                if (!AllocCtorLocalSlots(cx, methodFn, &ctorThisSlot,
                                         &ctorSupSlot))
                    return NULL;
                rwThisSlot = ctorThisSlot;
                rwSupSlot = ctorSupSlot;
            }
            if (!RewriteSuperTree(cx, ts, tc, innerBody, superExpr,
                                  superAtom, prototypeAtom, callAtom, applyAtom,
                                  protoAtom, rwThisSlot, rwSupSlot,
                                  isCtor, JS_FALSE, &arrowUsed))
                return NULL;
            if (isCtor && arrowUsed) {
                JSFunction *ctorFun;

                ctorFun = (JSFunction *)JS_GetPrivate(cx,
                              ATOM_TO_OBJECT(methodFn->pn_funAtom));
                if (ctorFun)
                    ctorFun->flags |= JSFUN_HEAVYWEIGHT;
                methodFn->pn_flags |= TCF_FUN_HEAVYWEIGHT;
                ctorArrowUsed = JS_TRUE;
            }
        } else {
            if (!HasInvalidSuperCall(cx, ts, innerBody, superAtom, applyAtom))
                return NULL;
        }
        if (isCtor) {
            ctorFn = methodFn;
            continue;
        }
        if (!isGenerator && !isAsync &&
            !js_PrependNewTargetGuard(cx, ts, tc, methodFn, JS_FALSE)) {
            return NULL;
        }
        if (isPrivate) {
            if (!PrivRegisterMember(cx, ts, privScope, methodAtom, isStatic,
                                    accKind ? PRIV_ACCESSOR : PRIV_METHOD,
                                    accKind, methodFn))
                return NULL;
            continue;
        }
        nameNode = ClassNameNode(cx, ts, tc, nameAtom, JSOP_NAME);
        if (!nameNode)
            return NULL;
        if (isStatic) {
            base = nameNode;
        } else {
            base = ClassDotNode(cx, ts, tc, nameNode, prototypeAtom);
            if (!base)
                return NULL;
        }
        semi = NewParseNode(cx, ts, PN_UNARY, tc);
        if (!semi)
            return NULL;
        semi->pn_type = TOK_SEMI;
        if (accKind != 0) {
            JSParseNode *callNode, *fnProp, *keyNode;
            callNode = NewParseNode(cx, ts, PN_LIST, tc);
            if (!callNode)
                return NULL;
            callNode->pn_type = TOK_LP;
            callNode->pn_op = JSOP_CALL;
            PN_INIT_LIST(callNode);
            fnProp = ClassDotNode(cx, ts, tc, base,
                                  accKind == 1 ? defGetterAtom : defSetterAtom);
            /* RetroZilla (card 160): computed accessor name is passed as
               the key expression itself instead of a string literal. */
            keyNode = nameExpr ? nameExpr : MakeStringNode(cx, ts, tc, methodAtom);
            if (!fnProp || !keyNode)
                return NULL;
            PN_APPEND(callNode, fnProp);
            PN_APPEND(callNode, keyNode);
            PN_APPEND(callNode, methodFn);
            semi->pn_kid = callNode;
        } else if (nameExpr) {
            /* RetroZilla (card 160): computed member name desugars to
               base[keyExpr] = method, i.e. a TOK_LB lvalue. */
            lhs = NewBinary(cx, TOK_LB, JSOP_SETELEM, base, nameExpr, tc);
            if (!lhs)
                return NULL;
            assign = NewBinary(cx, TOK_ASSIGN, JSOP_NOP, lhs, methodFn, tc);
            if (!assign)
                return NULL;
            semi->pn_kid = assign;
        } else {
            lhs = ClassDotNode(cx, ts, tc, base, methodAtom);
            if (!lhs)
                return NULL;
            lhs->pn_op = JSOP_SETPROP;
            assign = NewBinary(cx, TOK_ASSIGN, JSOP_NOP, lhs, methodFn, tc);
            if (!assign)
                return NULL;
            semi->pn_kid = assign;
        }
        PN_APPEND(members, semi);
    }

    /* Resolve private member references: anything not declared in this class
       must be declared in an enclosing class or it is a SyntaxError. */
    {
        PrivRef *pr;
        for (pr = privScope->refs; pr; pr = pr->next) {
            if (!PrivFindMember(privScope, pr->privAtom)) {
                ClassPrivateScope *anc = privScope->parent;
                JSBool found = JS_FALSE;
                while (anc) {
                    if (PrivFindMember(anc, pr->privAtom)) {
                        if (!PrivAddRef(cx, anc, pr->privAtom))
                            return NULL;
                        found = JS_TRUE;
                        break;
                    }
                    anc = anc->parent;
                }
                if (!found) {
                    js_ReportCompileErrorNumber(cx, ts,
                                                JSREPORT_TS | JSREPORT_ERROR,
                                                JSMSG_SYNTAX_ERROR);
                    return NULL;
                }
            }
        }
    }

    if (privScope->members) {
        PrivMember *pm;

        if (!RewritePrivateTree(cx, ts, tc, privScope, &ctorFn) ||
            !RewritePrivateTree(cx, ts, tc, privScope, &members) ||
            !RewritePrivateTree(cx, ts, tc, privScope, &instFields) ||
            !RewritePrivateTree(cx, ts, tc, privScope, &staticFields))
            return NULL;
        for (pm = privScope->members; pm; pm = pm->next) {
            if (!RewritePrivateTree(cx, ts, tc, privScope, &pm->fnNode) ||
                !RewritePrivateTree(cx, ts, tc, privScope, &pm->setFnNode))
                return NULL;
        }
    }

    block = NewParseNode(cx, ts, PN_LIST, tc);
    if (!block)
        return NULL;
    block->pn_type = TOK_LC;
    PN_INIT_LIST(block);

    /* Default constructor:
       typeof Super.apply === "function" ? Super.apply(this, arguments) : this;
       Guarded so extending native/XPConnect DOM interfaces (e.g. HTMLElement
       where HTMLElement.apply is undefined) does not throw TypeError. */
    if (!ctorFn) {
        JSFunction *fun;
        JSParseNode *bodyList, *semi, *callNode, *argsN;

        fun = js_NewFunction(cx, NULL, NULL, 0, JSFUN_LAMBDA, cx->fp->varobj,
                             nameAtom);
        if (!fun)
            return NULL;
        fun->flags |= JSFUN_INTERPRETED;
        ctorFn = NewParseNode(cx, ts, PN_FUNC, tc);
        if (!ctorFn)
            return NULL;
        ctorFn->pn_type = TOK_FUNCTION;
        ctorFn->pn_funAtom = js_AtomizeObject(cx, fun->object, 0);
        if (!ctorFn->pn_funAtom)
            return NULL;
        ctorFn->pn_op = JSOP_NAMEDFUNOBJ;
        bodyList = NewParseNode(cx, ts, PN_LIST, tc);
        if (!bodyList)
            return NULL;
        bodyList->pn_type = TOK_LC;
        PN_INIT_LIST(bodyList);
        if (superExpr) {
            if (!AllocCtorLocalSlots(cx, ctorFn, &ctorThisSlot, &ctorSupSlot))
                return NULL;
            argsN = ClassNameNode(cx, ts, tc, argumentsAtom, JSOP_NAME);
            callNode = NewParseNode(cx, ts, PN_LIST, tc);
            semi = NewParseNode(cx, ts, PN_UNARY, tc);
            if (!argsN || !callNode || !semi)
                return NULL;
            if (!RewriteSuperCallInPlace(cx, ts, tc, callNode, superExpr,
                                         applyAtom, argsN, protoAtom,
                                         ctorThisSlot, ctorSupSlot))
                return NULL;
            semi->pn_type = TOK_SEMI;
            semi->pn_kid = callNode;
            PN_APPEND(bodyList, semi);
        }
        ctorFn->pn_body = bodyList;
        ctorFn->pn_flags = 0;
        ctorFn->pn_tryCount = 0;
    }

    /*
     * RetroZilla (card 197): ES2022 public instance fields.  Desugar each
     * field initializer into a constructor assignment `this.x = <init>;`.
     * For derived classes the assignments are inserted immediately after
     * the (desugared) super(...) call statement; otherwise they are
     * prepended to the constructor body.
     */
    if ((instFields && instFields->pn_head) || privScope->needsBrand) {
        JSParseNode *body, *bodyList, *f, *semis, *semi, *pos, *stmt, *last;
        uint32 nSemis;

        semis = NewParseNode(cx, ts, PN_LIST, tc);
        if (!semis)
            return NULL;
        semis->pn_type = TOK_LC;
        PN_INIT_LIST(semis);
        nSemis = 0;
        last = NULL;
        if (privScope->needsBrand) {
            JSAtom *addAtom = js_Atomize(cx, "add", 3, 0);
            JSParseNode *brN, *dot, *callN, *thisN;
            if (!addAtom)
                return NULL;
            brN = ClassNameNode(cx, ts, tc, privScope->brandAtom, JSOP_NAME);
            thisN = ClassThisNode(cx, ts, tc);
            if (!brN || !thisN)
                return NULL;
            dot = ClassDotNode(cx, ts, tc, brN, addAtom);
            callN = NewParseNode(cx, ts, PN_LIST, tc);
            semi = NewParseNode(cx, ts, PN_UNARY, tc);
            if (!dot || !callN || !semi)
                return NULL;
            callN->pn_type = TOK_LP;
            callN->pn_op = JSOP_CALL;
            PN_INIT_LIST_1(callN, dot);
            PN_APPEND(callN, thisN);
            semi->pn_type = TOK_SEMI;
            semi->pn_kid = callN;
            PN_APPEND(semis, semi);
            last = semi;
            nSemis++;
        }
        f = instFields ? instFields->pn_head : NULL;
        for (; f; f = f->pn_next) {
            if (f->pn_type == TOK_PRIVATE_NAME) {
                JSAtom *setAtom = js_Atomize(cx, "set", 3, 0);
                JSParseNode *mapN, *dot, *thisN, *rhs, *callN;
                if (!setAtom)
                    return NULL;
                mapN = ClassNameNode(cx, ts, tc, f->pn_left->pn_atom, JSOP_NAME);
                thisN = ClassThisNode(cx, ts, tc);
                if (!mapN || !thisN)
                    return NULL;
                dot = ClassDotNode(cx, ts, tc, mapN, setAtom);
                rhs = f->pn_right ? f->pn_right : ClassVoid0Node(cx, ts, tc);
                callN = NewParseNode(cx, ts, PN_LIST, tc);
                semi = NewParseNode(cx, ts, PN_UNARY, tc);
                if (!dot || !rhs || !callN || !semi)
                    return NULL;
                callN->pn_type = TOK_LP;
                callN->pn_op = JSOP_CALL;
                PN_INIT_LIST_1(callN, dot);
                PN_APPEND(callN, thisN);
                PN_APPEND(callN, rhs);
                semi->pn_type = TOK_SEMI;
                semi->pn_kid = callN;
            } else {
                semi = ClassInstanceFieldSemi(cx, ts, tc, f);
                if (!semi)
                    return NULL;
            }
            PN_APPEND(semis, semi);
            last = semi;
            nSemis++;
        }

        body = ctorFn->pn_body;
        bodyList = (body->pn_arity == PN_NAME) ? body->pn_expr : body;
        pos = NULL;
        if (superExpr) {
            /* Find the rewritten super(...) call: a TOK_SEMI whose kid is
               the TOK_COMMA adoption expression produced by
               RewriteSuperCallInPlace. */
            for (stmt = bodyList->pn_head; stmt; stmt = stmt->pn_next) {
                if (stmt->pn_type == TOK_SEMI && stmt->pn_kid &&
                    stmt->pn_kid->pn_type == TOK_COMMA &&
                    stmt->pn_kid->pn_head &&
                    stmt->pn_kid->pn_head->pn_type == TOK_ASSIGN &&
                    stmt->pn_kid->pn_head->pn_right &&
                    stmt->pn_kid->pn_head->pn_right->pn_type == TOK_HOOK) {
                    pos = stmt;
                    break;
                }
            }
        }
        ClassSpliceList(bodyList, pos, semis->pn_head, last, nSemis);
    }

    /* Derived constructor finalization: rewrite `this` and `return` to use
       the adopted `$this` slot, prepend `$this = this;`, and append
       `return $this;` so builtin superclasses (Array, Error) return the
       newly constructed instance with the subclass prototype. */
    if (superExpr && ctorThisSlot >= 0) {
        JSParseNode *body, *bodyList, *initAssign, *initSemi, *retStmt;

        body = ctorFn->pn_body;
        bodyList = (body->pn_arity == PN_NAME) ? body->pn_expr : body;
        if (!RewriteCtorThisAndReturn(cx, ts, tc, body, ctorThisSlot,
                                      ctorSupSlot))
            return NULL;
        initAssign = NewBinary(cx, TOK_ASSIGN, JSOP_NOP,
                               ClassLocalNode(cx, ts, tc, JSOP_SETLOCAL,
                                              ctorThisSlot),
                               ClassThisNode(cx, ts, tc), tc);
        initSemi = NewParseNode(cx, ts, PN_UNARY, tc);
        retStmt = NewParseNode(cx, ts, PN_UNARY, tc);
        if (!initAssign || !initSemi || !retStmt)
            return NULL;
        initSemi->pn_type = TOK_SEMI;
        initSemi->pn_kid = initAssign;
        ClassSpliceList(bodyList, NULL, initSemi, initSemi, 1);
        retStmt->pn_type = TOK_RETURN;
        retStmt->pn_kid = ClassLocalNode(cx, ts, tc, JSOP_GETLOCAL,
                                         ctorThisSlot);
        if (!retStmt->pn_kid)
            return NULL;
        PN_APPEND(bodyList, retStmt);
    }

    /* When a derived constructor captures `$rz_this`/`$rz_sup` in an arrow
       function, `Name.__proto__ = Super` below would sever `Name` from its
       compiler `fun->object` and break `call_resolve` for those locals.
       Delegate `Name` to `Name.$rz_impl`, whose `__proto__` stays intact. */
    if (superExpr && ctorArrowUsed && ctorFn) {
        JSAtom *implAtom;
        JSFunction *outerFun;
        JSParseNode *outerBody, *retN, *callN, *applyDot, *implDot, *nameN;
        JSParseNode *thisN, *argsN;

        implAtom = js_Atomize(cx, "$rz_impl", 8, 0);
        if (!implAtom)
            return NULL;
        ctorImplFn = ctorFn;
        ctorImplFn->pn_op = JSOP_ANONFUNOBJ;

        outerFun = js_NewFunction(cx, NULL, NULL, 0, JSFUN_LAMBDA,
                                  cx->fp->varobj, nameAtom);
        if (!outerFun)
            return NULL;
        outerFun->flags |= JSFUN_INTERPRETED;
        ctorFn = NewParseNode(cx, ts, PN_FUNC, tc);
        outerBody = NewParseNode(cx, ts, PN_LIST, tc);
        retN = NewParseNode(cx, ts, PN_UNARY, tc);
        callN = NewParseNode(cx, ts, PN_LIST, tc);
        nameN = ClassNameNode(cx, ts, tc, nameAtom, JSOP_NAME);
        implDot = ClassDotNode(cx, ts, tc, nameN, implAtom);
        applyDot = ClassDotNode(cx, ts, tc, implDot, applyAtom);
        thisN = ClassThisNode(cx, ts, tc);
        argsN = ClassNameNode(cx, ts, tc, argumentsAtom, JSOP_NAME);
        if (!ctorFn || !outerBody || !retN || !callN || !nameN ||
            !implDot || !applyDot || !thisN || !argsN)
            return NULL;
        ctorFn->pn_type = TOK_FUNCTION;
        ctorFn->pn_funAtom = js_AtomizeObject(cx, outerFun->object, 0);
        if (!ctorFn->pn_funAtom)
            return NULL;
        ctorFn->pn_op = JSOP_NAMEDFUNOBJ;
        ctorFn->pn_flags = 0;
        ctorFn->pn_tryCount = 0;
        callN->pn_type = TOK_LP;
        callN->pn_op = JSOP_CALL;
        PN_INIT_LIST_1(callN, applyDot);
        PN_APPEND(callN, thisN);
        PN_APPEND(callN, argsN);
        retN->pn_type = TOK_RETURN;
        retN->pn_op = JSOP_RETURN;
        retN->pn_kid = callN;
        outerBody->pn_type = TOK_LC;
        PN_INIT_LIST_1(outerBody, retN);
        ctorFn->pn_body = outerBody;
    }

    if (ctorFn && !js_PrependNewTargetGuard(cx, ts, tc, ctorFn, JS_TRUE))
        return NULL;

    /* var Name = <constructor>; (proper var binding via BindVarOrConst) */
    {
        BindData data;
        JSParseNode *varPn, *nameNode;

        data.pn = NULL;
        data.ts = ts;
        data.obj = cx->fp->varobj;
        data.op = JSOP_DEFVAR;
        data.binder = BindVarOrConst;
        data.u.var.fun = cx->fp->fun;
        data.u.var.clasp = OBJ_GET_CLASS(cx, data.obj);
        if (data.u.var.fun && data.u.var.clasp == &js_FunctionClass) {
            data.u.var.getter = js_GetLocalVariable;
            data.u.var.setter = js_SetLocalVariable;
        } else if (data.u.var.fun && data.u.var.clasp == &js_CallClass) {
            data.u.var.getter = js_GetCallVariable;
            data.u.var.setter = js_SetCallVariable;
        } else {
            data.u.var.getter = data.u.var.clasp->getProperty;
            data.u.var.setter = data.u.var.clasp->setProperty;
        }
        data.u.var.attrs = JSPROP_PERMANENT;
        if (!data.binder(cx, &data, nameAtom, tc))
            return NULL;
        nameNode = NewParseNode(cx, ts, PN_NAME, tc);
        if (!nameNode)
            return NULL;
        nameNode->pn_type = TOK_NAME;
        nameNode->pn_op = JSOP_SETNAME;
        nameNode->pn_atom = nameAtom;
        nameNode->pn_expr = ctorFn;
        nameNode->pn_slot = -1;
        nameNode->pn_attrs = JSPROP_PERMANENT;
        varPn = NewParseNode(cx, ts, PN_LIST, tc);
        if (!varPn)
            return NULL;
        varPn->pn_type = TOK_VAR;
        varPn->pn_op = JSOP_DEFVAR;
        varPn->pn_extra |= PNX_POPVAR;
        PN_INIT_LIST(varPn);
        PN_APPEND(varPn, nameNode);
        PN_APPEND(block, varPn);
    }

    /* Prototype setup for extends. */
    if (superExpr) {
        JSParseNode *nameNode, *lhs, *rhs, *objLit, *assign, *semi;

        /* Name.prototype = {}; */
        nameNode = ClassNameNode(cx, ts, tc, nameAtom, JSOP_NAME);
        lhs = ClassDotNode(cx, ts, tc, nameNode, prototypeAtom);
        lhs->pn_op = JSOP_SETPROP;
        objLit = NewParseNode(cx, ts, PN_LIST, tc);
        assign = NewBinary(cx, TOK_ASSIGN, JSOP_NOP, lhs, objLit, tc);
        semi = NewParseNode(cx, ts, PN_UNARY, tc);
        if (!nameNode || !lhs || !objLit || !assign || !semi)
            return NULL;
        objLit->pn_type = TOK_RC;
        PN_INIT_LIST(objLit);
        semi->pn_type = TOK_SEMI;
        semi->pn_kid = assign;
        PN_APPEND(block, semi);

        /* Name.prototype.__proto__ = Super.prototype; */
        nameNode = ClassNameNode(cx, ts, tc, nameAtom, JSOP_NAME);
        lhs = ClassDotNode(cx, ts, tc,
                           ClassDotNode(cx, ts, tc, nameNode, prototypeAtom),
                           protoAtom);
        lhs->pn_op = JSOP_SETPROP;
        rhs = ClassDotNode(cx, ts, tc, CloneExprNode(cx, ts, tc, superExpr), prototypeAtom);
        assign = NewBinary(cx, TOK_ASSIGN, JSOP_NOP, lhs, rhs, tc);
        semi = NewParseNode(cx, ts, PN_UNARY, tc);
        if (!nameNode || !lhs || !rhs || !assign || !semi)
            return NULL;
        semi->pn_type = TOK_SEMI;
        semi->pn_kid = assign;
        PN_APPEND(block, semi);

        /* Name.prototype.constructor = Name; */
        nameNode = ClassNameNode(cx, ts, tc, nameAtom, JSOP_NAME);
        lhs = ClassDotNode(cx, ts, tc,
                           ClassDotNode(cx, ts, tc, nameNode, prototypeAtom),
                           ctorAtom);
        lhs->pn_op = JSOP_SETPROP;
        rhs = ClassNameNode(cx, ts, tc, nameAtom, JSOP_NAME);
        assign = NewBinary(cx, TOK_ASSIGN, JSOP_NOP, lhs, rhs, tc);
        semi = NewParseNode(cx, ts, PN_UNARY, tc);
        if (!nameNode || !lhs || !rhs || !assign || !semi)
            return NULL;
        semi->pn_type = TOK_SEMI;
        semi->pn_kid = assign;
        PN_APPEND(block, semi);

        if (ctorImplFn) {
            JSAtom *implAtom = js_Atomize(cx, "$rz_impl", 8, 0);
            JSParseNode *protoLhs, *protoRhs;

            if (!implAtom)
                return NULL;
            /* Name.$rz_impl = <ctorImplFn>; */
            nameNode = ClassNameNode(cx, ts, tc, nameAtom, JSOP_NAME);
            lhs = ClassDotNode(cx, ts, tc, nameNode, implAtom);
            if (lhs)
                lhs->pn_op = JSOP_SETPROP;
            assign = NewBinary(cx, TOK_ASSIGN, JSOP_NOP, lhs, ctorImplFn, tc);
            semi = NewParseNode(cx, ts, PN_UNARY, tc);
            if (!nameNode || !lhs || !assign || !semi)
                return NULL;
            semi->pn_type = TOK_SEMI;
            semi->pn_kid = assign;
            PN_APPEND(block, semi);

            /* Name.$rz_impl.prototype = Name.prototype; */
            nameNode = ClassNameNode(cx, ts, tc, nameAtom, JSOP_NAME);
            protoLhs = ClassDotNode(cx, ts, tc,
                                    ClassDotNode(cx, ts, tc, nameNode, implAtom),
                                    prototypeAtom);
            if (protoLhs)
                protoLhs->pn_op = JSOP_SETPROP;
            protoRhs = ClassDotNode(cx, ts, tc,
                                    ClassNameNode(cx, ts, tc, nameAtom, JSOP_NAME),
                                    prototypeAtom);
            assign = NewBinary(cx, TOK_ASSIGN, JSOP_NOP, protoLhs, protoRhs, tc);
            semi = NewParseNode(cx, ts, PN_UNARY, tc);
            if (!nameNode || !protoLhs || !protoRhs || !assign || !semi)
                return NULL;
            semi->pn_type = TOK_SEMI;
            semi->pn_kid = assign;
            PN_APPEND(block, semi);
        }

        /* Static inheritance for JS subclasses:
           typeof Super.call === "function" ? (Name.__proto__ = Super) : null;
           Do not re-proto onto native DOM interfaces (e.g. HTMLElement) which
           do not inherit Function.prototype. */
        {
            JSParseNode *superCopy1, *superCopy2, *condDot, *cond;
            JSParseNode *nullN, *tern;

            superCopy1 = CloneExprNode(cx, ts, tc, superExpr);
            superCopy2 = CloneExprNode(cx, ts, tc, superExpr);
            condDot = ClassDotNode(cx, ts, tc, superCopy1, callAtom);
            cond = ClassTypeofFnCond(cx, ts, tc, condDot);
            nameNode = ClassNameNode(cx, ts, tc, nameAtom, JSOP_NAME);
            lhs = ClassDotNode(cx, ts, tc, nameNode, protoAtom);
            if (lhs)
                lhs->pn_op = JSOP_SETPROP;
            assign = NewBinary(cx, TOK_ASSIGN, JSOP_NOP, lhs, superCopy2, tc);
            nullN = NewParseNode(cx, ts, PN_NULLARY, tc);
            tern = NewParseNode(cx, ts, PN_TERNARY, tc);
            semi = NewParseNode(cx, ts, PN_UNARY, tc);
            if (!superCopy1 || !superCopy2 || !condDot || !cond ||
                !nameNode || !lhs || !assign || !nullN || !tern || !semi)
                return NULL;
            nullN->pn_type = TOK_PRIMARY;
            nullN->pn_op = JSOP_NULL;
            nullN->pn_kid = NULL;
            tern->pn_type = TOK_HOOK;
            tern->pn_op = JSOP_NOP;
            tern->pn_kid1 = cond;
            tern->pn_kid2 = assign;
            tern->pn_kid3 = nullN;
            semi->pn_type = TOK_SEMI;
            semi->pn_kid = tern;
            PN_APPEND(block, semi);
        }
    }

    /* Method/static assignments: splice the whole member chain. */
    if (members->pn_head) {
        *block->pn_tail = members->pn_head;
        block->pn_tail = members->pn_tail;
        block->pn_count += members->pn_count;
    }

    /*
     * RetroZilla (card 197): ES2022 public static fields.  Desugar each
     * static field initializer into an assignment on the class object,
     * `Name.y = <init>;`, evaluated right after the class definition in
     * declaration order.
     */
    if (staticFields && staticFields->pn_head) {
        JSParseNode *f, *nameNode, *lhs, *rhs, *assign, *semi;

        for (f = staticFields->pn_head; f; f = f->pn_next) {
            if (f->pn_type == TOK_LC) {
                /* static { ... } block: (function() { ... }).call(Name); */
                JSParseNode *dot, *callN;
                dot = ClassDotNode(cx, ts, tc, f->pn_kid, callAtom);
                nameNode = ClassNameNode(cx, ts, tc, nameAtom, JSOP_NAME);
                callN = NewParseNode(cx, ts, PN_LIST, tc);
                semi = NewParseNode(cx, ts, PN_UNARY, tc);
                if (!dot || !nameNode || !callN || !semi)
                    return NULL;
                callN->pn_type = TOK_LP;
                callN->pn_op = JSOP_CALL;
                PN_INIT_LIST_1(callN, dot);
                PN_APPEND(callN, nameNode);
                semi->pn_type = TOK_SEMI;
                semi->pn_kid = callN;
                PN_APPEND(block, semi);
                continue;
            }
            if (f->pn_type == TOK_PRIVATE_NAME) {
                lhs = ClassNameNode(cx, ts, tc, f->pn_left->pn_atom,
                                    JSOP_SETNAME);
                rhs = f->pn_right ? f->pn_right : ClassVoid0Node(cx, ts, tc);
                if (!lhs || !rhs)
                    return NULL;
                assign = NewBinary(cx, TOK_ASSIGN, JSOP_NOP, lhs, rhs, tc);
                semi = NewParseNode(cx, ts, PN_UNARY, tc);
                if (!assign || !semi)
                    return NULL;
                semi->pn_type = TOK_SEMI;
                semi->pn_kid = assign;
                PN_APPEND(block, semi);
                continue;
            }
            nameNode = ClassNameNode(cx, ts, tc, nameAtom, JSOP_NAME);
            if (!nameNode)
                return NULL;
            if (f->pn_op == JSOP_SETELEM) {
                lhs = NewBinary(cx, TOK_LB, JSOP_SETELEM, nameNode,
                                f->pn_left, tc);
                if (!lhs)
                    return NULL;
            } else {
                lhs = ClassDotNode(cx, ts, tc, nameNode, f->pn_left->pn_atom);
                if (!lhs)
                    return NULL;
                lhs->pn_op = JSOP_SETPROP;
            }
            rhs = f->pn_right;
            if (!rhs) {
                rhs = ClassVoid0Node(cx, ts, tc);
                if (!rhs)
                    return NULL;
            }
            assign = NewBinary(cx, TOK_ASSIGN, JSOP_NOP, lhs, rhs, tc);
            semi = NewParseNode(cx, ts, PN_UNARY, tc);
            if (!assign || !semi)
                return NULL;
            semi->pn_type = TOK_SEMI;
            semi->pn_kid = assign;
            PN_APPEND(block, semi);
        }
    }

    if (!exprContext && !privScope->members)
        return block;

    /* Class expression (or class with private members):
       (function(){ <privVars>; <block>; return Name; })() */
    {
        JSFunction *fun2;
        JSParseNode *anon, *bodyList, *ret, *nameNode, *iife;

        fun2 = js_NewFunction(cx, NULL, NULL, 0, JSFUN_LAMBDA, cx->fp->varobj,
                              NULL);
        if (!fun2)
            return NULL;
        fun2->flags |= JSFUN_INTERPRETED;
        if (privScope->members)
            fun2->flags |= JSFUN_HEAVYWEIGHT;
        anon = NewParseNode(cx, ts, PN_FUNC, tc);
        if (!anon)
            return NULL;
        anon->pn_type = TOK_FUNCTION;
        anon->pn_funAtom = js_AtomizeObject(cx, fun2->object, 0);
        if (!anon->pn_funAtom)
            return NULL;
        anon->pn_op = JSOP_ANONFUNOBJ;
        bodyList = NewParseNode(cx, ts, PN_LIST, tc);
        ret = NewParseNode(cx, ts, PN_UNARY, tc);
        nameNode = ClassNameNode(cx, ts, tc, nameAtom, JSOP_NAME);
        iife = NewParseNode(cx, ts, PN_LIST, tc);
        if (!bodyList || !ret || !nameNode || !iife)
            return NULL;
        bodyList->pn_type = TOK_LC;
        PN_INIT_LIST(bodyList);

        if (privScope->members) {
            JSParseNode *hInit, *hVar;
            PrivMember *pm;

            hInit = MakePrivHelpersInit(cx, ts, tc);
            if (!hInit)
                return NULL;
            hVar = BindFunLocalVar(cx, ts, tc, fun2, privScope->helpersAtom,
                                   hInit);
            if (!hVar)
                return NULL;
            PN_APPEND(bodyList, hVar);

            if (privScope->needsBrand) {
                JSParseNode *bInit = MakePrivNewCall(cx, ts, tc, "WeakSet");
                JSParseNode *bVar = bInit ? BindFunLocalVar(cx, ts, tc, fun2,
                                                            privScope->brandAtom,
                                                            bInit) : NULL;
                if (!bVar)
                    return NULL;
                PN_APPEND(bodyList, bVar);
            }
            if (privScope->needsTmps) {
                JSParseNode *tVar = BindFunLocalVar(cx, ts, tc, fun2,
                                                    privScope->tmpAtom, NULL);
                JSParseNode *oVar = BindFunLocalVar(cx, ts, tc, fun2,
                                                    privScope->oldAtom, NULL);
                if (!tVar || !oVar)
                    return NULL;
                PN_APPEND(bodyList, tVar);
                PN_APPEND(bodyList, oVar);
            }
            for (pm = privScope->members; pm; pm = pm->next) {
                if (pm->kind == PRIV_FIELD && !pm->isStatic) {
                    JSParseNode *wInit = MakePrivNewCall(cx, ts, tc, "WeakMap");
                    JSParseNode *wVar = wInit ? BindFunLocalVar(cx, ts, tc, fun2,
                                                                pm->varAtom,
                                                                wInit) : NULL;
                    if (!wVar)
                        return NULL;
                    PN_APPEND(bodyList, wVar);
                } else if (pm->kind == PRIV_FIELD && pm->isStatic) {
                    JSParseNode *sVar = BindFunLocalVar(cx, ts, tc, fun2,
                                                        pm->varAtom, NULL);
                    if (!sVar)
                        return NULL;
                    PN_APPEND(bodyList, sVar);
                } else {
                    if (pm->varAtom) {
                        JSParseNode *mVar = BindFunLocalVar(cx, ts, tc, fun2,
                                                            pm->varAtom,
                                                            pm->fnNode);
                        if (!mVar)
                            return NULL;
                        PN_APPEND(bodyList, mVar);
                    }
                    if (pm->setAtom) {
                        JSParseNode *sVar = BindFunLocalVar(cx, ts, tc, fun2,
                                                            pm->setAtom,
                                                            pm->setFnNode);
                        if (!sVar)
                            return NULL;
                        PN_APPEND(bodyList, sVar);
                    }
                }
            }
        }

        if (block->pn_head) {
            *bodyList->pn_tail = block->pn_head;
            bodyList->pn_tail = block->pn_tail;
            bodyList->pn_count += block->pn_count;
        }
        ret->pn_type = TOK_RETURN;
        ret->pn_kid = nameNode;
        PN_APPEND(bodyList, ret);
        anon->pn_body = bodyList;
        anon->pn_flags = privScope->members ? TCF_FUN_HEAVYWEIGHT : 0;
        anon->pn_tryCount = 0;
        iife->pn_type = TOK_LP;
        iife->pn_op = JSOP_CALL;
        PN_INIT_LIST_1(iife, anon);
        if (exprContext)
            return iife;

        /* Class declaration with private members: var Name = <iife>; */
        {
            JSParseNode *declBlk, *declName, *declVar;
            declBlk = NewParseNode(cx, ts, PN_LIST, tc);
            declName = NewParseNode(cx, ts, PN_NAME, tc);
            declVar = NewParseNode(cx, ts, PN_LIST, tc);
            if (!declBlk || !declName || !declVar)
                return NULL;
            declName->pn_type = TOK_NAME;
            declName->pn_op = JSOP_SETNAME;
            declName->pn_atom = nameAtom;
            declName->pn_expr = iife;
            declName->pn_slot = -1;
            declName->pn_attrs = JSPROP_PERMANENT;
            declVar->pn_type = TOK_VAR;
            declVar->pn_op = JSOP_DEFVAR;
            declVar->pn_extra |= PNX_POPVAR;
            PN_INIT_LIST_1(declVar, declName);
            declBlk->pn_type = TOK_LC;
            PN_INIT_LIST_1(declBlk, declVar);
            return declBlk;
        }
    }
}

JSParseNode *
ParseClass(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
           JSBool exprContext)
{
    JSAtom *extendsAtom, *nameAtom;
    JSParseNode *superExpr, *res;
    JSTokenType tt;
    ClassPrivateScope privScope;
    static jsint classCounter = 0;
    uintN savedStrict;

    extendsAtom = js_Atomize(cx, "extends", 7, 0);
    if (!extendsAtom)
        return NULL;

    /* Optional class name; anonymous classes only in expression context. */
    tt = js_GetToken(cx, ts);
    if (tt == TOK_NAME && CURRENT_TOKEN(ts).t_atom != extendsAtom) {
        nameAtom = CURRENT_TOKEN(ts).t_atom;
    } else {
        char nbuf[40];
        js_UngetToken(ts);
        if (!exprContext) {
            js_ReportCompileErrorNumber(cx, ts, JSREPORT_TS | JSREPORT_ERROR,
                                        JSMSG_MISSING_FORMAL, "class");
            return NULL;
        }
        JS_snprintf(nbuf, sizeof nbuf, "$class%d", (int)++classCounter);
        nameAtom = js_Atomize(cx, nbuf, strlen(nbuf), 0);
        if (!nameAtom)
            return NULL;
    }

    /* Optional extends clause. */
    superExpr = NULL;
    if (js_PeekToken(cx, ts) == TOK_NAME) {
        js_GetToken(cx, ts);
        if (CURRENT_TOKEN(ts).t_atom == extendsAtom) {
            superExpr = AssignExpr(cx, ts, tc);
            if (!superExpr)
                return NULL;
        } else {
            js_UngetToken(ts);
        }
    }

    memset(&privScope, 0, sizeof(ClassPrivateScope));
    privScope.classAtom = nameAtom;
    privScope.parent = gPrivateScopeTop;
    gPrivateScopeTop = &privScope;

    savedStrict = (tc->flags & RZ_TCF_STRICT);
    tc->flags |= RZ_TCF_STRICT;
    res = ParseClassImpl(cx, ts, tc, exprContext, nameAtom, superExpr,
                         &privScope);
    tc->flags = (tc->flags & ~RZ_TCF_STRICT) | savedStrict;

    gPrivateScopeTop = privScope.parent;
    PrivFreeScope(cx, &privScope);
    return res;
}

/* Return JS_TRUE if pn contains a TOK_NAME node with the given atom
   (without descending into nested TOK_FUNCTION bodies). */
static JSBool
TreeHasNameAtom(JSParseNode *pn, JSAtom *atom)
{
    JSParseNode *k;

    if (!pn)
        return JS_FALSE;
    if (pn->pn_type == TOK_NAME && pn->pn_arity == PN_NAME &&
        pn->pn_atom == atom) {
        return JS_TRUE;
    }
    switch (pn->pn_arity) {
      case PN_LIST:
        for (k = pn->pn_head; k; k = k->pn_next) {
            if (TreeHasNameAtom(k, atom))
                return JS_TRUE;
        }
        break;
      case PN_UNARY:
        return TreeHasNameAtom(pn->pn_kid, atom);
      case PN_BINARY:
        return TreeHasNameAtom(pn->pn_left, atom) ||
               TreeHasNameAtom(pn->pn_right, atom);
      case PN_TERNARY:
        return TreeHasNameAtom(pn->pn_kid1, atom) ||
               TreeHasNameAtom(pn->pn_kid2, atom) ||
               TreeHasNameAtom(pn->pn_kid3, atom);
      case PN_NAME:
        return TreeHasNameAtom(pn->pn_expr, atom);
      default:
        break;
    }
    return JS_FALSE;
}

/* Wrap an arrow function node in an IIFE capturing lexical `this` and/or
   `new.target` when referenced in the arrow body. */
static JSParseNode *js_BuildVoidZero(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc);
JSParseNode *js_BuildNewTargetExpr(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc);

JSParseNode *
js_WrapArrowBindings(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
                     JSObject *varobj, JSParseNode *pn, JSParseNode *body,
                     JSBool usesThis)
{
    JSAtom *ntArrowAtom, *atAtom, *wrapObjAtom;
    JSBool usesNewTarget;
    JSFunction *wrapFun;
    JSTreeContext wraptc;
    JSParseNode *wrapFn, *wrapBody, *wrapRet, *callWrap;
    JSParseNode *thisArg, *ntArg;
    jsint slot;

    ntArrowAtom = js_Atomize(cx, "__arrow_new_target", 18, 0);
    if (!ntArrowAtom)
        return NULL;
    usesNewTarget = TreeHasNameAtom(body, ntArrowAtom);
    if (!usesThis && !usesNewTarget)
        return pn;

    atAtom = js_Atomize(cx, "__arrow_this", 12, 0);
    if (!atAtom)
        return NULL;
    wrapFun = js_NewFunction(cx, NULL, NULL, 0, JSFUN_LAMBDA, varobj, NULL);
    if (!wrapFun)
        return NULL;
    wrapFun->flags |= JSFUN_INTERPRETED;
    wrapObjAtom = js_AtomizeObject(cx, wrapFun->object, 0);
    if (!wrapObjAtom)
        return NULL;
    TREE_CONTEXT_INIT(&wraptc);
    wraptc.flags |= TCF_IN_FUNCTION;
    slot = 0;
    if (usesThis) {
        if (!js_AddHiddenProperty(cx, wrapFun->object, ATOM_TO_JSID(atAtom),
                                  js_GetArgument, js_SetArgument,
                                  SPROP_INVALID_SLOT,
                                  JSPROP_ENUMERATE | JSPROP_PERMANENT |
                                  JSPROP_SHARED,
                                  SPROP_HAS_SHORTID, slot++)) {
            return NULL;
        }
    }
    if (usesNewTarget) {
        if (!js_AddHiddenProperty(cx, wrapFun->object,
                                  ATOM_TO_JSID(ntArrowAtom),
                                  js_GetArgument, js_SetArgument,
                                  SPROP_INVALID_SLOT,
                                  JSPROP_ENUMERATE | JSPROP_PERMANENT |
                                  JSPROP_SHARED,
                                  SPROP_HAS_SHORTID, slot++)) {
            return NULL;
        }
    }
    wrapFun->nargs = (uint16)slot;
    wrapRet = NewParseNode(cx, ts, PN_UNARY, &wraptc);
    wrapBody = NewParseNode(cx, ts, PN_LIST, &wraptc);
    wrapFn = NewParseNode(cx, ts, PN_FUNC, tc);
    if (!wrapRet || !wrapBody || !wrapFn)
        return NULL;
    wrapRet->pn_type = TOK_RETURN;
    wrapRet->pn_op = JSOP_RETURN;
    wrapRet->pn_kid = pn;
    wrapBody->pn_type = TOK_LC;
    PN_INIT_LIST_1(wrapBody, wrapRet);
    wrapFn->pn_type = TOK_FUNCTION;
    wrapFn->pn_op = JSOP_ANONFUNOBJ;
    wrapFn->pn_funAtom = wrapObjAtom;
    wrapFn->pn_body = wrapBody;
    wrapFn->pn_flags = (wraptc.flags & (TCF_FUN_FLAGS | TCF_HAS_DEFXMLNS)) |
                       TCF_FUN_HEAVYWEIGHT;
    wrapFn->pn_tryCount = wraptc.tryCount;
    wrapFun->flags |= JSFUN_HEAVYWEIGHT;
    TREE_CONTEXT_FINISH(&wraptc);

    callWrap = NewParseNode(cx, ts, PN_LIST, tc);
    if (!callWrap)
        return NULL;
    callWrap->pn_type = TOK_LP;
    callWrap->pn_op = JSOP_CALL;
    PN_INIT_LIST_1(callWrap, wrapFn);

    if (usesThis) {
        if (tc->flags & TCF_IN_ARROW) {
            thisArg = NewParseNode(cx, ts, PN_NAME, tc);
            if (!thisArg)
                return NULL;
            thisArg->pn_type = TOK_NAME;
            thisArg->pn_op = JSOP_NAME;
            thisArg->pn_atom = atAtom;
            thisArg->pn_slot = -1;
            thisArg->pn_expr = NULL;
            tc->flags |= TCF_ARROW_USES_THIS;
        } else {
            thisArg = NewParseNode(cx, ts, PN_NULLARY, tc);
            if (!thisArg)
                return NULL;
            thisArg->pn_type = TOK_PRIMARY;
            thisArg->pn_op = JSOP_THIS;
        }
        PN_APPEND(callWrap, thisArg);
    }
    if (usesNewTarget) {
        if (tc->flags & TCF_IN_ARROW) {
            ntArg = NewParseNode(cx, ts, PN_NAME, tc);
            if (!ntArg)
                return NULL;
            ntArg->pn_type = TOK_NAME;
            ntArg->pn_op = JSOP_NAME;
            ntArg->pn_atom = ntArrowAtom;
            ntArg->pn_slot = -1;
            ntArg->pn_expr = NULL;
        } else if (tc->flags & TCF_IN_FUNCTION) {
            ntArg = js_BuildNewTargetExpr(cx, ts, tc);
            if (!ntArg)
                return NULL;
        } else {
            ntArg = js_BuildVoidZero(cx, ts, tc);
            if (!ntArg)
                return NULL;
        }
        PN_APPEND(callWrap, ntArg);
    }
    return callWrap;
}

/* Build `void 0` parse node. */
JSParseNode *
js_BuildVoidZero(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc)
{
    JSParseNode *num, *voidN;

    num = NewParseNode(cx, ts, PN_NULLARY, tc);
    voidN = NewParseNode(cx, ts, PN_UNARY, tc);
    if (!num || !voidN)
        return NULL;
    num->pn_type = TOK_NUMBER;
    num->pn_op = JSOP_NUMBER;
    num->pn_dval = 0;
    voidN->pn_type = TOK_UNARYOP;
    voidN->pn_op = JSOP_VOID;
    voidN->pn_kid = num;
    return voidN;
}

/* Build an ES2015 new.target expression for a non-arrow function without
   relying on lazy global helpers:
     (this && typeof arguments === "object" && arguments.callee &&
      arguments.callee.prototype &&
      (typeof arguments.callee.prototype === "object" ||
       typeof arguments.callee.prototype === "function") &&
      (this instanceof arguments.callee))
     ? ((this.constructor && this.constructor != Object)
        ? this.constructor : arguments.callee)
     : (void 0) */
JSParseNode *
js_BuildNewTargetExpr(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc)
{
    JSAtom *argsAtom, *calleeAtom, *protoAtom, *ctorAtom, *objAtom;
    JSParseNode *this1, *this2, *this3, *this4, *this5;
    JSParseNode *args1, *args2, *args3, *args4, *args5;
    JSParseNode *callee1, *callee2, *callee3, *callee4, *callee5;
    JSParseNode *proto1, *proto2, *proto3;
    JSParseNode *typeofArgs, *typeofProtoObj, *typeofProtoFn, *protoObjOrFn;
    JSParseNode *instOf, *cond;
    JSParseNode *ctor1, *ctor2, *ctor3, *objN, *ctorNeqObj, *ctorCond, *thenExpr;
    JSParseNode *elseExpr, *tern;

    argsAtom = cx->runtime->atomState.argumentsAtom;
    calleeAtom = js_Atomize(cx, "callee", 6, 0);
    protoAtom = js_Atomize(cx, "prototype", 9, 0);
    ctorAtom = js_Atomize(cx, "constructor", 11, 0);
    objAtom = js_Atomize(cx, "Object", 6, 0);
    if (!argsAtom || !calleeAtom || !protoAtom || !ctorAtom || !objAtom)
        return NULL;

    this1 = ClassThisNode(cx, ts, tc);
    this2 = ClassThisNode(cx, ts, tc);
    this3 = ClassThisNode(cx, ts, tc);
    this4 = ClassThisNode(cx, ts, tc);
    this5 = ClassThisNode(cx, ts, tc);
    args1 = ClassNameNode(cx, ts, tc, argsAtom, JSOP_NAME);
    args2 = ClassNameNode(cx, ts, tc, argsAtom, JSOP_NAME);
    args3 = ClassNameNode(cx, ts, tc, argsAtom, JSOP_NAME);
    args4 = ClassNameNode(cx, ts, tc, argsAtom, JSOP_NAME);
    args5 = ClassNameNode(cx, ts, tc, argsAtom, JSOP_NAME);
    callee1 = ClassDotNode(cx, ts, tc, args2, calleeAtom);
    callee2 = ClassDotNode(cx, ts, tc, args3, calleeAtom);
    callee3 = ClassDotNode(cx, ts, tc, args4, calleeAtom);
    callee4 = ClassDotNode(cx, ts, tc, args5, calleeAtom);
    callee5 = ClassDotNode(cx, ts, tc,
                           ClassNameNode(cx, ts, tc, argsAtom, JSOP_NAME),
                           calleeAtom);
    proto1 = ClassDotNode(cx, ts, tc, callee2, protoAtom);
    proto2 = ClassDotNode(cx, ts, tc, callee3, protoAtom);
    proto3 = ClassDotNode(cx, ts, tc, callee4, protoAtom);
    typeofArgs = ClassTypeofEqCond(cx, ts, tc, args1, "object", 6);
    typeofProtoObj = ClassTypeofEqCond(cx, ts, tc, proto2, "object", 6);
    typeofProtoFn = ClassTypeofFnCond(cx, ts, tc, proto3);
    protoObjOrFn = NewBinary(cx, TOK_OR, JSOP_OR, typeofProtoObj, typeofProtoFn, tc);
    instOf = NewBinary(cx, TOK_INSTANCEOF, JSOP_INSTANCEOF, this2, callee5, tc);
    if (!this1 || !this2 || !this3 || !this4 || !this5 ||
        !args1 || !args2 || !args3 || !args4 || !args5 ||
        !callee1 || !callee2 || !callee3 || !callee4 || !callee5 ||
        !proto1 || !proto2 || !proto3 ||
        !typeofArgs || !typeofProtoObj || !typeofProtoFn ||
        !protoObjOrFn || !instOf) {
        return NULL;
    }

    cond = NewBinary(cx, TOK_AND, JSOP_AND, this1, typeofArgs, tc);
    cond = NewBinary(cx, TOK_AND, JSOP_AND, cond, callee1, tc);
    cond = NewBinary(cx, TOK_AND, JSOP_AND, cond, proto1, tc);
    cond = NewBinary(cx, TOK_AND, JSOP_AND, cond, protoObjOrFn, tc);
    cond = NewBinary(cx, TOK_AND, JSOP_AND, cond, instOf, tc);

    ctor1 = ClassDotNode(cx, ts, tc, this3, ctorAtom);
    ctor2 = ClassDotNode(cx, ts, tc, this4, ctorAtom);
    ctor3 = ClassDotNode(cx, ts, tc, this5, ctorAtom);
    objN = ClassNameNode(cx, ts, tc, objAtom, JSOP_NAME);
    ctorNeqObj = NewBinary(cx, TOK_EQOP, JSOP_NEW_NE, ctor2, objN, tc);
    ctorCond = NewBinary(cx, TOK_AND, JSOP_AND, ctor1, ctorNeqObj, tc);
    thenExpr = NewParseNode(cx, ts, PN_TERNARY, tc);
    elseExpr = js_BuildVoidZero(cx, ts, tc);
    tern = NewParseNode(cx, ts, PN_TERNARY, tc);
    if (!cond || !ctor1 || !ctor2 || !ctor3 || !objN || !ctorNeqObj ||
        !ctorCond || !thenExpr || !elseExpr || !tern) {
        return NULL;
    }
    thenExpr->pn_type = TOK_HOOK;
    thenExpr->pn_op = JSOP_NOP;
    thenExpr->pn_kid1 = ctorCond;
    thenExpr->pn_kid2 = ctor3;
    thenExpr->pn_kid3 = callee1 ? ClassDotNode(cx, ts, tc,
                                  ClassNameNode(cx, ts, tc, argsAtom, JSOP_NAME),
                                  calleeAtom) : NULL;
    if (!thenExpr->pn_kid3)
        return NULL;
    tern->pn_type = TOK_HOOK;
    tern->pn_op = JSOP_NOP;
    tern->pn_kid1 = cond;
    tern->pn_kid2 = thenExpr;
    tern->pn_kid3 = elseExpr;
    return tern;
}

/*
 * Parse the statements in a block, creating a TOK_LC node that lists the
 * statements' trees.  If called from block-parsing code, the caller must
 * match { before and } after.
 */
/* Prepend a runtime new.target guard to a class constructor (requireNew=JS_TRUE)
   or a non-constructible shorthand/class method (requireNew=JS_FALSE). */
JSBool
js_PrependNewTargetGuard(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
                         JSParseNode *fnNode, JSBool requireNew)
{
    JSParseNode *body, *bodyList, *ntExpr, *cond;
    JSParseNode *typeErrNode, *msgNode, *newNode, *throwStmt, *ifNode;
    JSAtom *typeErrAtom, *msgAtom;
    const char *msg;

    if (!fnNode || !fnNode->pn_body)
        return JS_TRUE;
    body = fnNode->pn_body;
    bodyList = (body->pn_arity == PN_NAME) ? body->pn_expr : body;
    if (!bodyList || bodyList->pn_arity != PN_LIST)
        return JS_TRUE;

    ntExpr = js_BuildNewTargetExpr(cx, ts, tc);
    if (!ntExpr)
        return JS_FALSE;

    if (requireNew) {
        cond = NewParseNode(cx, ts, PN_UNARY, tc);
        if (!cond)
            return JS_FALSE;
        cond->pn_type = TOK_UNARYOP;
        cond->pn_op = JSOP_NOT;
        cond->pn_kid = ntExpr;
    } else {
        cond = ntExpr;
    }

    typeErrAtom = js_Atomize(cx, "TypeError", 9, 0);
    msg = requireNew
          ? "Class constructor cannot be invoked without 'new'"
          : "Method is not a constructor";
    msgAtom = js_Atomize(cx, msg, strlen(msg), 0);
    if (!typeErrAtom || !msgAtom)
        return JS_FALSE;

    typeErrNode = ClassNameNode(cx, ts, tc, typeErrAtom, JSOP_NAME);
    msgNode = MakeStringNode(cx, ts, tc, msgAtom);
    newNode = NewParseNode(cx, ts, PN_LIST, tc);
    throwStmt = NewParseNode(cx, ts, PN_UNARY, tc);
    ifNode = NewParseNode(cx, ts, PN_TERNARY, tc);
    if (!typeErrNode || !msgNode || !newNode || !throwStmt || !ifNode)
        return JS_FALSE;

    newNode->pn_type = TOK_NEW;
    newNode->pn_op = JSOP_NEW;
    PN_INIT_LIST_1(newNode, typeErrNode);
    PN_APPEND(newNode, msgNode);

    throwStmt->pn_type = TOK_THROW;
    throwStmt->pn_op = JSOP_THROW;
    throwStmt->pn_kid = newNode;

    ifNode->pn_type = TOK_IF;
    ifNode->pn_op = JSOP_NOP;
    ifNode->pn_kid1 = cond;
    ifNode->pn_kid2 = throwStmt;
    ifNode->pn_kid3 = NULL;

    ClassSpliceList(bodyList, NULL, ifNode, ifNode, 1);
    return JS_TRUE;
}

/* RetroZilla (card 042): for (x of iterable) desugared to a while loop over
   the @@iterator protocol (well-known string key "@@iterator"), with an
   array-like (length/index) fallback:
     for (x of E) B  ==>
     {
       var $coll = E;
       var $f = $coll["@@iterator"];
       var $it = typeof $f === "function" ? $f.call($coll) : null;
       var $i = 0, $r;
       while (true) {
         if ($it) {
           $r = $it.next();
           if ($r.done) break;
           x = $r.value;
         } else {
           if ($i >= $coll.length) break;
           x = $coll[$i];
           $i = $i + 1;
         }
         B
       }
     }
*/

