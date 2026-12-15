/* -*- Mode: C; tab-width: 8; indent-tabs-mode: nil; c-basic-offset: 4 -*-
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
 * either the GNU General Public License Version 2 or later (the "GPL"),
 * or the GNU Lesser General Public License Version 2.1 or later (the "LGPL"),
 * in which case the provisions of the GPL or the LGPL are applicable instead
 * of those above. If you wish to allow use of your version of this file only
 * under the terms of either the GPL or the LGPL, and not to allow others to
 * use your version of this file under the terms of the MPL, indicate your
 * decision by deleting the provisions above and replace them with the notice
 * and other provisions required by the GPL or the LGPL. If you do not delete
 * the provisions above, a recipient may use your version of this file under
 * the terms of any one of the MPL, the GPL, or the LGPL.
 *
 * ***** END LICENSE BLOCK ***** */

/*
 * RetroZilla (card 194): shared declarations for the split parser TUs
 * (jsparse.c, jsparse_class.c, jsparse_iter.c).  The includer must have
 * included the usual js/src headers (jsapi.h, jsparse.h, jsemit.h, ...)
 * already.  Strict C89.
 */

#ifndef rz_jsparse_internal_h___
#define rz_jsparse_internal_h___

/*
 * JS parsers, from lowest to highest precedence.
 *
 * Each parser takes a context, a token stream, and a tree context struct.
 * Each returns a parse node tree or null on error.
 */

typedef JSParseNode *
JSParser(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc);

typedef JSParseNode *
JSMemberParser(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
               JSBool allowCallSyntax);

typedef JSParseNode *
JSPrimaryParser(JSContext *cx, JSTokenStream *ts, JSTreeContext *tc,
                JSTokenType tt, JSBool afterDot);

/* Cross-TU parsers (defined in jsparse.c). */
extern JSParser AssignExpr;
extern JSParser Statement;

/*
 * Insist that the next token be of type tt, or report errno and return null.
 * NB: this macro uses cx and ts from its lexical environment.
 */
#ifndef MUST_MATCH_TOKEN
#define MUST_MATCH_TOKEN(tt, errno)                                           \
    JS_BEGIN_MACRO                                                            \
        if (js_GetToken(cx, ts) != tt) {                                      \
            js_ReportCompileErrorNumber(cx, ts, JSREPORT_TS | JSREPORT_ERROR, \
                            errno);                                           \
            return NULL;                                                      \
        }                                                                     \
    JS_END_MACRO
#endif

#ifndef CHECK_RECURSION
#define CHECK_RECURSION()                                                     \
    JS_BEGIN_MACRO                                                            \
        int stackDummy;                                                       \
        if (!JS_CHECK_STACK_SIZE(cx, stackDummy)) {                           \
            js_ReportCompileErrorNumber(cx, ts, JSREPORT_TS | JSREPORT_ERROR, \
                                        JSMSG_OVER_RECURSED);                 \
            return NULL;                                                      \
        }                                                                     \
    JS_END_MACRO
#endif

/*
 * Shared binder state used by the variable/destructuring parsers and by the
 * ES6 class/for-of seams (jsparse_class.c, jsparse_iter.c).
 */
typedef struct BindData BindData;

typedef JSBool
(*Binder)(JSContext *cx, BindData *data, JSAtom *atom, JSTreeContext *tc);

struct BindData {
    JSParseNode             *pn;                /* error source coordinate */
    JSTokenStream           *ts;                /* fallback if pn is null */
    JSObject                *obj;               /* the variable object */
    JSOp                    op;                 /* prolog bytecode or nop */
    Binder                  binder;             /* binder, discriminates u */
    union {
        struct {
            JSFunction      *fun;               /* must come first! see next */
        } arg;
        struct {
            JSFunction      *fun;               /* this overlays u.arg.fun */
            JSClass         *clasp;
            JSPropertyOp    getter;
            JSPropertyOp    setter;
            uintN           attrs;
        } var;
        struct {
            jsuint          index;
            uintN           overflow;
        } let;
    } u;
};

/*
 * Given BindData *data and JSREPORT_* flags, expand to the second and third
 * actual parameters to js_ReportCompileErrorNumber.  Prefer reporting via pn
 * to reporting via ts, for better destructuring error pointers.
 */
#ifndef BIND_DATA_REPORT_ARGS
#define BIND_DATA_REPORT_ARGS(data, flags)                                    \
    (data)->pn ? (void *)(data)->pn : (void *)(data)->ts,                     \
    ((data)->pn ? JSREPORT_PN : JSREPORT_TS) | (flags)
#endif

/* Shared parse-node helpers (defined in jsparse.c). */
extern JSParseNode *RecycleTree(JSParseNode *pn, JSTreeContext *tc);
extern JSParseNode *NewParseNode(JSContext *cx, JSTokenStream *ts,
                                 JSParseNodeArity arity, JSTreeContext *tc);
extern JSParseNode *NewBinary(JSContext *cx, JSTokenType tt, JSOp op,
                              JSParseNode *left, JSParseNode *right,
                              JSTreeContext *tc);
extern JSParseNode *FunctionBody(JSContext *cx, JSTokenStream *ts,
                                 JSFunction *fun, JSTreeContext *tc);
extern JSParseNode *FunctionDef(JSContext *cx, JSTokenStream *ts,
                                JSTreeContext *tc, JSBool lambda);
extern JSBool BumpFormalCount(JSContext *cx, JSFunction *fun);
extern JSBool BindArg(JSContext *cx, BindData *data, JSAtom *atom,
                      JSTreeContext *tc);
extern JSBool BindDestructuringArg(JSContext *cx, BindData *data, JSAtom *atom,
                                   JSTreeContext *tc);
extern JSBool BindVarOrConst(JSContext *cx, BindData *data, JSAtom *atom,
                             JSTreeContext *tc);
extern JSParseNode *DestructuringExpr(JSContext *cx, BindData *data,
                                      JSTreeContext *tc, JSTokenType tt);
extern JSParseNode *MakeStringNode(JSContext *cx, JSTokenStream *ts,
                                   JSTreeContext *tc, JSAtom *atom);

/* JSTreeContext.flags bit for async generator functions (async function*). */
#ifndef RZ_TCF_FUN_IS_ASYNC_GEN
#define RZ_TCF_FUN_IS_ASYNC_GEN 0x4000
#endif

/* ES6 class seam (defined in jsparse_class.c). */
extern JSParseNode *ParseClass(JSContext *cx, JSTokenStream *ts,
                               JSTreeContext *tc, JSBool isStatement);
extern JSParseNode *ClassNameNode(JSContext *cx, JSTokenStream *ts,
                                  JSTreeContext *tc, JSAtom *atom, JSOp op);
extern JSParseNode *ClassDotNode(JSContext *cx, JSTokenStream *ts,
                                 JSTreeContext *tc, JSParseNode *obj,
                                 JSAtom *atom);
extern JSParseNode *ClassThisNode(JSContext *cx, JSTokenStream *ts,
                                  JSTreeContext *tc);
extern JSParseNode *CloneExprNode(JSContext *cx, JSTokenStream *ts,
                                  JSTreeContext *tc, JSParseNode *pn);
extern JSBool ClassInPrivateScope(void);
extern JSParseNode *ParsePrivateMemberAccess(JSContext *cx, JSTokenStream *ts,
                                             JSTreeContext *tc,
                                             JSParseNode *obj, JSAtom *atom);
extern JSParseNode *ParsePrivateIn(JSContext *cx, JSTokenStream *ts,
                                   JSTreeContext *tc, JSAtom *atom,
                                   JSParseNode *rhs);

/* ES6 for-of / destructuring / async-generator seam (jsparse_iter.c). */
extern JSParseNode *ParseForOf(JSContext *cx, JSTokenStream *ts,
                               JSTreeContext *tc, JSStmtInfo *stmtInfo,
                               JSParseNode *lhs, JSTokenType declTt);
extern JSParseNode *ParseForOfEx(JSContext *cx, JSTokenStream *ts,
                                 JSTreeContext *tc, JSStmtInfo *stmtInfo,
                                 JSParseNode *lhs, JSTokenType declTt,
                                 JSBool isForAwait);
extern JSParseNode *MakeAsyncGenAwaitNode(JSContext *cx, JSTokenStream *ts,
                                          JSTreeContext *tc, JSParseNode *expr);
extern JSParseNode *MakeAsyncGenBody(JSContext *cx, JSTokenStream *ts,
                                     JSTreeContext *tc, JSFunction *outerFun,
                                     JSParseNode *genFnNode);

#endif /* rz_jsparse_internal_h___ */
