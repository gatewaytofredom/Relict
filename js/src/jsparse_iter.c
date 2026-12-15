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
 * RetroZilla (card 194): ES6 for-of / destructuring-pattern seam extracted
 * from jsparse.c into its own translation unit (jsparse_iter.c):
 * ParseForOf and its node-building helpers.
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

#if JS_HAS_DESTRUCTURING
#include "jsdhash.h"
#endif

#include "jsparse_internal.h"

static JSParseNode *
ForOfNameNode(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
              JSAtom *atom, JSOp op)
{
    return ClassNameNode(cx, ts, tc, atom, op);
}

static JSParseNode *
ForOfStrNode(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
             const char *str)
{
    JSParseNode *pn = NewParseNode(cx, ts, PN_NAME, tc);
    if (!pn)
        return NULL;
    pn->pn_type = TOK_STRING;
    pn->pn_op = JSOP_STRING;
    pn->pn_atom = js_Atomize(cx, str, strlen(str), 0);
    pn->pn_expr = NULL;
    pn->pn_slot = -1;
    pn->pn_attrs = 0;
    return pn;
}

static JSParseNode *
ForOfNumNode(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc, jsdouble d)
{
    JSParseNode *pn = NewParseNode(cx, ts, PN_NULLARY, tc);
    if (!pn)
        return NULL;
    pn->pn_type = TOK_NUMBER;
    pn->pn_op = JSOP_NUMBER;
    pn->pn_dval = d;    /* NB: pn_dval shares pn_u with pn_kid; do not touch kid */
    return pn;
}

static JSParseNode *
ForOfVarDecl2(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
              JSAtom *atom, JSParseNode *init, JSParseNode **outName)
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
    if (!data.binder(cx, &data, atom, tc))
        return NULL;
    nameNode = NewParseNode(cx, ts, PN_NAME, tc);
    if (!nameNode)
        return NULL;
    nameNode->pn_type = TOK_NAME;
    nameNode->pn_op = init ? JSOP_SETNAME : JSOP_NAME;
    nameNode->pn_atom = atom;
    nameNode->pn_expr = init;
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
    if (outName)
        *outName = nameNode;
    return varPn;
}

static JSParseNode *
ForOfVarDecl(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
             JSAtom *atom, JSParseNode *init)
{
    return ForOfVarDecl2(cx, ts, tc, atom, init, NULL);
}

JSParseNode *
ParseForOf(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
           JSStmtInfo *stmtInfo, JSParseNode *lhs, JSTokenType declTt)
{
    JSParseNode *rhs, *body, *block, *whilePn, *loopBody, *ifPn, *thenBlk;
    JSParseNode *elseBlk, *objLit, *cond, *callN, *tern, *if2, *if3, *semi;
    JSParseNode *assign, *lhsT, *lhsE, *brk, *brk2, *plus, *elem2, *dot;
    JSParseNode *tryPn, *finBlk, *finIf, *finThen, *finCall, *finNotD;
    JSAtom *ofAtom, *cAtom, *fAtom, *itAtom, *iAtom, *rAtom, *dAtom;
    JSAtom *retAtom, *returnAtom, *atIterAtom;
    JSAtom *callAtom, *doneAtom, *valueAtom, *lengthAtom, *nextAtom;
    char nbuf[32];
    static jsint forOfCounter = 0;
    JSBool isDecl;

    /* current token is the 'of' name */
    rhs = AssignExpr(cx, ts, tc);
    if (!rhs)
        return NULL;
    MUST_MATCH_TOKEN(TOK_RP, JSMSG_PAREN_AFTER_FOR);

    isDecl = (declTt == TOK_VAR || declTt == TOK_LET);
    stmtInfo->type = STMT_WHILE_LOOP;
    body = Statement(cx, ts, tc);
    if (!body)
        return NULL;

    JS_snprintf(nbuf, sizeof nbuf, "$of%d", (int)++forOfCounter);
    ofAtom = js_Atomize(cx, nbuf, strlen(nbuf), 0);
    cAtom = js_Atomize(cx, "c", 1, 0);
    fAtom = js_Atomize(cx, "f", 1, 0);
    itAtom = js_Atomize(cx, "it", 2, 0);
    iAtom = js_Atomize(cx, "i", 1, 0);
    rAtom = js_Atomize(cx, "r", 1, 0);
    dAtom = js_Atomize(cx, "d", 1, 0);
    retAtom = js_Atomize(cx, "ret", 3, 0);
    returnAtom = js_Atomize(cx, "return", 6, 0);
    atIterAtom = js_Atomize(cx, "@@iterator", 10, 0);
    callAtom = js_Atomize(cx, "call", 4, 0);
    doneAtom = js_Atomize(cx, "done", 4, 0);
    valueAtom = js_Atomize(cx, "value", 5, 0);
    lengthAtom = js_Atomize(cx, "length", 6, 0);
    nextAtom = js_Atomize(cx, "next", 4, 0);
    if (!ofAtom || !cAtom || !fAtom || !itAtom || !iAtom || !rAtom ||
        !dAtom || !retAtom || !returnAtom || !atIterAtom || !callAtom ||
        !doneAtom || !valueAtom || !lengthAtom || !nextAtom)
        return NULL;

    block = NewParseNode(cx, ts, PN_LIST, tc);
    if (!block)
        return NULL;
    block->pn_type = TOK_LC;
    PN_INIT_LIST(block);

    /* var $ofN = {}; */
    objLit = NewParseNode(cx, ts, PN_LIST, tc);
    if (!objLit)
        return NULL;
    objLit->pn_type = TOK_RC;
    PN_INIT_LIST(objLit);
    { JSParseNode *tmpv_ = ForOfVarDecl(cx, ts, tc, ofAtom, objLit);
      if (!tmpv_)
          return NULL;
      PN_APPEND(block, tmpv_); }

    /* helper macros via locals: name node for $ofN */
#define FOROF_NAME(op) ForOfNameNode(cx, ts, tc, ofAtom, (op))
#define FOROF_DOT(obj, atom, op) ClassDotNode(cx, ts, tc, (obj), (atom))
#define FOROF_ASSIGN(lhs, rhs) NewBinary(cx, TOK_ASSIGN, JSOP_NOP, (lhs), (rhs), tc)
#define FOROF_SEMI(kid) do { JSParseNode *s_ = NewParseNode(cx, ts, PN_UNARY, tc); \
        if (!s_) return NULL; s_->pn_type = TOK_SEMI; s_->pn_kid = (kid); \
        PN_APPEND(block, s_); } while (0)

    /* $ofN.c = E; */
    dot = FOROF_DOT(FOROF_NAME(JSOP_NAME), cAtom, JSOP_GETPROP);
    if (!dot)
        return NULL;
    dot->pn_op = JSOP_SETPROP;
    assign = FOROF_ASSIGN(dot, rhs);
    if (!assign)
        return NULL;
    FOROF_SEMI(assign);

    /* $ofN.f = $ofN.c["@@iterator"]; (dot access on the atom) */
    dot = FOROF_DOT(FOROF_DOT(FOROF_NAME(JSOP_NAME), cAtom, JSOP_GETPROP), atIterAtom, JSOP_GETPROP);
    if (!dot)
        return NULL;
    { JSParseNode *lhs_ = FOROF_DOT(FOROF_NAME(JSOP_NAME), fAtom, JSOP_GETPROP);
      if (!lhs_)
          return NULL;
      lhs_->pn_op = JSOP_SETPROP;
      assign = FOROF_ASSIGN(lhs_, dot);
      if (!assign)
          return NULL;
      FOROF_SEMI(assign); }

    /* $ofN.it = typeof $ofN.f === "function" ? $ofN.f.call($ofN.c) : null; */
    {
        JSParseNode *typeofN, *strN, *nullN, *dotN, *collArg;
        typeofN = NewParseNode(cx, ts, PN_UNARY, tc);
        strN = ForOfStrNode(cx, ts, tc, "function");
        nullN = NewParseNode(cx, ts, PN_NULLARY, tc);
        callN = NewParseNode(cx, ts, PN_LIST, tc);
        dotN = FOROF_DOT(FOROF_DOT(FOROF_NAME(JSOP_NAME), fAtom, JSOP_GETPROP), callAtom, JSOP_GETPROP);
        collArg = FOROF_DOT(FOROF_NAME(JSOP_NAME), cAtom, JSOP_GETPROP);
        if (!typeofN || !strN || !nullN || !callN || !dotN || !collArg)
            return NULL;
        typeofN->pn_type = TOK_UNARYOP;
        typeofN->pn_op = JSOP_TYPEOF;
        typeofN->pn_kid = FOROF_DOT(FOROF_NAME(JSOP_NAME), fAtom, JSOP_GETPROP);
        nullN->pn_type = TOK_PRIMARY;
        nullN->pn_op = JSOP_NULL;
        nullN->pn_kid = NULL;
        callN->pn_type = TOK_LP;
        callN->pn_op = JSOP_CALL;
        PN_INIT_LIST_1(callN, dotN);
        PN_APPEND(callN, collArg);
        cond = NewBinary(cx, TOK_EQOP, JSOP_NEW_EQ, typeofN, strN, tc);
        tern = NewParseNode(cx, ts, PN_TERNARY, tc);
        if (!cond || !tern || !typeofN->pn_kid)
            return NULL;
        tern->pn_type = TOK_HOOK;
        tern->pn_op = JSOP_NOP;
        tern->pn_kid1 = cond;
        tern->pn_kid2 = callN;
        tern->pn_kid3 = nullN;
        { JSParseNode *lhs_ = FOROF_DOT(FOROF_NAME(JSOP_NAME), itAtom, JSOP_GETPROP);
          if (!lhs_)
              return NULL;
          lhs_->pn_op = JSOP_SETPROP;
          assign = FOROF_ASSIGN(lhs_, tern);
          if (!assign)
              return NULL;
          FOROF_SEMI(assign); }
    }

    /* $ofN.i = 0; */
    {
        JSParseNode *lhs_ = FOROF_DOT(FOROF_NAME(JSOP_NAME), iAtom, JSOP_GETPROP);
        JSParseNode *num0 = ForOfNumNode(cx, ts, tc, 0);
        if (!lhs_ || !num0)
            return NULL;
        lhs_->pn_op = JSOP_SETPROP;
        assign = FOROF_ASSIGN(lhs_, num0);
        if (!assign)
            return NULL;
        FOROF_SEMI(assign);
    }

    /* $ofN.d = 0; (0 = iterator active, 1 = done or next() threw) */
    {
        JSParseNode *lhs_ = FOROF_DOT(FOROF_NAME(JSOP_NAME), dAtom, JSOP_GETPROP);
        JSParseNode *num0 = ForOfNumNode(cx, ts, tc, 0);
        if (!lhs_ || !num0)
            return NULL;
        lhs_->pn_op = JSOP_SETPROP;
        assign = FOROF_ASSIGN(lhs_, num0);
        if (!assign)
            return NULL;
        FOROF_SEMI(assign);
    }

    /* keep the loop variable's declaration */
    if (isDecl) {
        lhs->pn_extra |= PNX_FORINVAR;
        PN_APPEND(block, lhs);
    }

    /* lhs assignment targets (cloned per branch: no node sharing) */
    if (isDecl)
        lhsT = CloneExprNode(cx, ts, tc, lhs->pn_head);
    else
        lhsT = CloneExprNode(cx, ts, tc, lhs);
    lhsE = lhsT ? CloneExprNode(cx, ts, tc, lhsT) : NULL;
    if (!lhsT || !lhsE)
        return NULL;
    if (lhsT->pn_type == TOK_NAME)
        lhsT->pn_op = JSOP_SETNAME;
    if (lhsE->pn_type == TOK_NAME)
        lhsE->pn_op = JSOP_SETNAME;
    if (lhsT->pn_type == TOK_DOT)
        lhsT->pn_op = JSOP_SETPROP;
    if (lhsE->pn_type == TOK_DOT)
        lhsE->pn_op = JSOP_SETPROP;

    /* while (true) { ... } */
    whilePn = NewParseNode(cx, ts, PN_BINARY, tc);
    loopBody = NewParseNode(cx, ts, PN_LIST, tc);
    if (!whilePn || !loopBody)
        return NULL;
    whilePn->pn_type = TOK_WHILE;
    {
        JSParseNode *trueN = NewParseNode(cx, ts, PN_NULLARY, tc);
        if (!trueN)
            return NULL;
        trueN->pn_type = TOK_PRIMARY;
        trueN->pn_op = JSOP_TRUE;
        trueN->pn_kid = NULL;
        whilePn->pn_left = trueN;
    }
    loopBody->pn_type = TOK_LC;
    PN_INIT_LIST(loopBody);

    /* if ($ofN.it) { $ofN.r = $ofN.it.next(); if ($ofN.r.done) break; x = $ofN.r.value; }
       else { if ($ofN.i >= $ofN.c.length) break; x = $ofN.c[$ofN.i]; $ofN.i = $ofN.i + 1; } */
    ifPn = NewParseNode(cx, ts, PN_TERNARY, tc);
    thenBlk = NewParseNode(cx, ts, PN_LIST, tc);
    elseBlk = NewParseNode(cx, ts, PN_LIST, tc);
    if (!ifPn || !thenBlk || !elseBlk)
        return NULL;
    ifPn->pn_type = TOK_IF;
    ifPn->pn_kid1 = FOROF_DOT(FOROF_NAME(JSOP_NAME), itAtom, JSOP_GETPROP);
    ifPn->pn_kid2 = thenBlk;
    ifPn->pn_kid3 = elseBlk;
    thenBlk->pn_type = TOK_LC;
    PN_INIT_LIST(thenBlk);
    elseBlk->pn_type = TOK_LC;
    PN_INIT_LIST(elseBlk);

    /* then: $ofN.d = 1; $ofN.r = $ofN.it.next(); $ofN.d = 0; */
    {
        JSParseNode *lhs_ = FOROF_DOT(FOROF_NAME(JSOP_NAME), dAtom, JSOP_GETPROP);
        JSParseNode *num1 = ForOfNumNode(cx, ts, tc, 1);
        if (!lhs_ || !num1)
            return NULL;
        lhs_->pn_op = JSOP_SETPROP;
        assign = FOROF_ASSIGN(lhs_, num1);
        semi = NewParseNode(cx, ts, PN_UNARY, tc);
        if (!assign || !semi)
            return NULL;
        semi->pn_type = TOK_SEMI;
        semi->pn_kid = assign;
        PN_APPEND(thenBlk, semi);
    }
    callN = NewParseNode(cx, ts, PN_LIST, tc);
    if (!callN)
        return NULL;
    callN->pn_type = TOK_LP;
    callN->pn_op = JSOP_CALL;
    dot = FOROF_DOT(FOROF_DOT(FOROF_NAME(JSOP_NAME), itAtom, JSOP_GETPROP), nextAtom, JSOP_GETPROP);
    if (!dot)
        return NULL;
    PN_INIT_LIST_1(callN, dot);
    { JSParseNode *lhs_ = FOROF_DOT(FOROF_NAME(JSOP_NAME), rAtom, JSOP_GETPROP);
      if (!lhs_)
          return NULL;
      lhs_->pn_op = JSOP_SETPROP;
      assign = FOROF_ASSIGN(lhs_, callN);
      semi = NewParseNode(cx, ts, PN_UNARY, tc);
      if (!assign || !semi)
          return NULL;
      semi->pn_type = TOK_SEMI;
      semi->pn_kid = assign;
      PN_APPEND(thenBlk, semi); }
    {
        JSParseNode *lhs_ = FOROF_DOT(FOROF_NAME(JSOP_NAME), dAtom, JSOP_GETPROP);
        JSParseNode *num0 = ForOfNumNode(cx, ts, tc, 0);
        if (!lhs_ || !num0)
            return NULL;
        lhs_->pn_op = JSOP_SETPROP;
        assign = FOROF_ASSIGN(lhs_, num0);
        semi = NewParseNode(cx, ts, PN_UNARY, tc);
        if (!assign || !semi)
            return NULL;
        semi->pn_type = TOK_SEMI;
        semi->pn_kid = assign;
        PN_APPEND(thenBlk, semi);
    }

    /* then: if ($ofN.r.done) { $ofN.d = 1; break; } */
    if2 = NewParseNode(cx, ts, PN_TERNARY, tc);
    brk = NewParseNode(cx, ts, PN_NULLARY, tc);
    if (!if2 || !brk)
        return NULL;
    if2->pn_type = TOK_IF;
    if2->pn_kid1 = FOROF_DOT(FOROF_DOT(FOROF_NAME(JSOP_NAME), rAtom, JSOP_GETPROP), doneAtom, JSOP_GETPROP);
    brk->pn_type = TOK_BREAK;
    brk->pn_atom = NULL;
    brk->pn_kid = NULL;
    brk->pn_kid3 = NULL;
    {
        JSParseNode *doneBlk = NewParseNode(cx, ts, PN_LIST, tc);
        JSParseNode *lhs_ = FOROF_DOT(FOROF_NAME(JSOP_NAME), dAtom, JSOP_GETPROP);
        JSParseNode *num1 = ForOfNumNode(cx, ts, tc, 1);
        if (!doneBlk || !lhs_ || !num1)
            return NULL;
        doneBlk->pn_type = TOK_LC;
        PN_INIT_LIST(doneBlk);
        lhs_->pn_op = JSOP_SETPROP;
        assign = FOROF_ASSIGN(lhs_, num1);
        semi = NewParseNode(cx, ts, PN_UNARY, tc);
        if (!assign || !semi)
            return NULL;
        semi->pn_type = TOK_SEMI;
        semi->pn_kid = assign;
        PN_APPEND(doneBlk, semi);
        PN_APPEND(doneBlk, brk);
        if2->pn_kid2 = doneBlk;
    }
    if2->pn_kid3 = NULL;
    PN_APPEND(thenBlk, if2);

    /* then: x = $ofN.r.value; */
    dot = FOROF_DOT(FOROF_DOT(FOROF_NAME(JSOP_NAME), rAtom, JSOP_GETPROP), valueAtom, JSOP_GETPROP);
    assign = FOROF_ASSIGN(lhsT, dot);
    semi = NewParseNode(cx, ts, PN_UNARY, tc);
    if (!dot || !assign || !semi)
        return NULL;
    semi->pn_type = TOK_SEMI;
    semi->pn_kid = assign;
    PN_APPEND(thenBlk, semi);

    /* else: if ($ofN.i >= $ofN.c.length) break; */
    if3 = NewParseNode(cx, ts, PN_TERNARY, tc);
    brk2 = NewParseNode(cx, ts, PN_NULLARY, tc);
    cond = NewBinary(cx, TOK_RELOP, JSOP_GE,
                     FOROF_DOT(FOROF_NAME(JSOP_NAME), iAtom, JSOP_GETPROP),
                     FOROF_DOT(FOROF_DOT(FOROF_NAME(JSOP_NAME), cAtom, JSOP_GETPROP), lengthAtom, JSOP_GETPROP), tc);
    if (!if3 || !brk2 || !cond)
        return NULL;
    if3->pn_type = TOK_IF;
    if3->pn_kid1 = cond;
    brk2->pn_type = TOK_BREAK;
    brk2->pn_atom = NULL;
    brk2->pn_kid = NULL;
    brk2->pn_kid3 = NULL;
    if3->pn_kid2 = brk2;
    if3->pn_kid3 = NULL;
    PN_APPEND(elseBlk, if3);

    /* else: x = $ofN.c[$ofN.i]; */
    elem2 = NewParseNode(cx, ts, PN_BINARY, tc);
    if (!elem2)
        return NULL;
    elem2->pn_type = TOK_LB;
    elem2->pn_op = JSOP_GETELEM;
    elem2->pn_left = FOROF_DOT(FOROF_NAME(JSOP_NAME), cAtom, JSOP_GETPROP);
    elem2->pn_right = FOROF_DOT(FOROF_NAME(JSOP_NAME), iAtom, JSOP_GETPROP);
    assign = FOROF_ASSIGN(lhsE, elem2);
    semi = NewParseNode(cx, ts, PN_UNARY, tc);
    if (!elem2->pn_left || !elem2->pn_right || !assign || !semi)
        return NULL;
    semi->pn_type = TOK_SEMI;
    semi->pn_kid = assign;
    PN_APPEND(elseBlk, semi);

    /* else: $ofN.i = $ofN.i + 1; */
    plus = NewBinary(cx, TOK_PLUS, JSOP_ADD,
                     FOROF_DOT(FOROF_NAME(JSOP_NAME), iAtom, JSOP_GETPROP),
                     ForOfNumNode(cx, ts, tc, 1), tc);
    { JSParseNode *lhs_ = FOROF_DOT(FOROF_NAME(JSOP_NAME), iAtom, JSOP_GETPROP);
      if (!lhs_)
          return NULL;
      lhs_->pn_op = JSOP_SETPROP;
      assign = plus ? FOROF_ASSIGN(lhs_, plus) : NULL;
      semi = NewParseNode(cx, ts, PN_UNARY, tc);
      if (!assign || !semi || !plus)
          return NULL;
      semi->pn_type = TOK_SEMI;
      semi->pn_kid = assign;
      PN_APPEND(elseBlk, semi); }

    PN_APPEND(loopBody, ifPn);
    PN_APPEND(loopBody, body);
    whilePn->pn_right = loopBody;

    /*
     * Build try { whilePn } finally { if ($ofN.it && !$ofN.d) { ... } }.
     * Append tryPn before whilePn so PN_LAST(block) remains whilePn for
     * jsparse.c's ForLetBodyPerIterationDesugar; jsemit.c's TOK_LC handler
     * splices whilePn into tryPn->pn_kid1 at emit time.
     */
    tryPn = NewParseNode(cx, ts, PN_TERNARY, tc);
    finBlk = NewParseNode(cx, ts, PN_LIST, tc);
    finIf = NewParseNode(cx, ts, PN_TERNARY, tc);
    finThen = NewParseNode(cx, ts, PN_LIST, tc);
    finNotD = NewParseNode(cx, ts, PN_UNARY, tc);
    if (!tryPn || !finBlk || !finIf || !finThen || !finNotD)
        return NULL;
    finNotD->pn_type = TOK_UNARYOP;
    finNotD->pn_op = JSOP_NOT;
    finNotD->pn_kid = FOROF_DOT(FOROF_NAME(JSOP_NAME), dAtom, JSOP_GETPROP);
    cond = NewBinary(cx, TOK_AND, JSOP_AND,
                     FOROF_DOT(FOROF_NAME(JSOP_NAME), itAtom, JSOP_GETPROP),
                     finNotD, tc);
    if (!finNotD->pn_kid || !cond)
        return NULL;
    finThen->pn_type = TOK_LC;
    PN_INIT_LIST(finThen);

    /* $ofN.ret = $ofN.it.return; */
    {
        JSParseNode *lhs_ = FOROF_DOT(FOROF_NAME(JSOP_NAME), retAtom, JSOP_GETPROP);
        JSParseNode *rhs_ = FOROF_DOT(FOROF_DOT(FOROF_NAME(JSOP_NAME), itAtom, JSOP_GETPROP),
                                      returnAtom, JSOP_GETPROP);
        if (!lhs_ || !rhs_)
            return NULL;
        lhs_->pn_op = JSOP_SETPROP;
        assign = FOROF_ASSIGN(lhs_, rhs_);
        semi = NewParseNode(cx, ts, PN_UNARY, tc);
        if (!assign || !semi)
            return NULL;
        semi->pn_type = TOK_SEMI;
        semi->pn_kid = assign;
        PN_APPEND(finThen, semi);
    }

    /* if (typeof $ofN.ret === "function") $ofN.ret.call($ofN.it); */
    {
        JSParseNode *typeofN, *strN, *dotN, *itArg, *ifFin;
        typeofN = NewParseNode(cx, ts, PN_UNARY, tc);
        strN = ForOfStrNode(cx, ts, tc, "function");
        finCall = NewParseNode(cx, ts, PN_LIST, tc);
        dotN = FOROF_DOT(FOROF_DOT(FOROF_NAME(JSOP_NAME), retAtom, JSOP_GETPROP),
                         callAtom, JSOP_GETPROP);
        itArg = FOROF_DOT(FOROF_NAME(JSOP_NAME), itAtom, JSOP_GETPROP);
        if (!typeofN || !strN || !finCall || !dotN || !itArg)
            return NULL;
        typeofN->pn_type = TOK_UNARYOP;
        typeofN->pn_op = JSOP_TYPEOF;
        typeofN->pn_kid = FOROF_DOT(FOROF_NAME(JSOP_NAME), retAtom, JSOP_GETPROP);
        if (!typeofN->pn_kid)
            return NULL;
        finCall->pn_type = TOK_LP;
        finCall->pn_op = JSOP_CALL;
        PN_INIT_LIST_1(finCall, dotN);
        PN_APPEND(finCall, itArg);
        semi = NewParseNode(cx, ts, PN_UNARY, tc);
        ifFin = NewParseNode(cx, ts, PN_TERNARY, tc);
        if (!semi || !ifFin)
            return NULL;
        semi->pn_type = TOK_SEMI;
        semi->pn_kid = finCall;
        ifFin->pn_type = TOK_IF;
        ifFin->pn_kid1 = NewBinary(cx, TOK_EQOP, JSOP_NEW_EQ, typeofN, strN, tc);
        ifFin->pn_kid2 = semi;
        ifFin->pn_kid3 = NULL;
        if (!ifFin->pn_kid1)
            return NULL;
        PN_APPEND(finThen, ifFin);
    }

    finIf->pn_type = TOK_IF;
    finIf->pn_kid1 = cond;
    finIf->pn_kid2 = finThen;
    finIf->pn_kid3 = NULL;
    finBlk->pn_type = TOK_LC;
    PN_INIT_LIST(finBlk);
    PN_APPEND(finBlk, finIf);

    tryPn->pn_type = TOK_TRY;
    tryPn->pn_op = JSOP_NOP;
    tryPn->pn_kid1 = NULL;
    tryPn->pn_kid2 = NULL;
    tryPn->pn_kid3 = finBlk;
    tc->tryCount += 2;

    PN_APPEND(block, tryPn);
    PN_APPEND(block, whilePn);
    return block;
}
