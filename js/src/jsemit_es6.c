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
 * JS bytecode generation.
 */
#include "jsstddef.h"
#ifdef HAVE_MEMORY_H
#include <memory.h>


#endif

/*
 * RetroZilla (card 194): ES6 bytecode emitters extracted from jsemit.c into
 * their own translation unit (jsemit_es6.c): destructuring/group-assignment
 * decl emitters, spread markers, nullish coalescing, optional chaining and
 * yield.
 */
#include <string.h>
#include "jstypes.h"
#include "jsarena.h" /* Added by JSIFY */
#include "jsutil.h" /* Added by JSIFY */
#include "jsbit.h"
#include "jsprf.h"
#include "jsapi.h"
#include "jsatom.h"
#include "jscntxt.h"
#include "jsconfig.h"
#include "jsemit.h"
#include "jsfun.h"
#include "jsnum.h"
#include "jsopcode.h"
#include "jsparse.h"
#include "jsregexp.h"
#include "jsscan.h"
#include "jsscope.h"
#include "jsscript.h"

/* Shared jsemit.c helpers used by the ES6 emitters below. */
extern ptrdiff_t EmitJump(JSContext *cx, JSCodeGenerator *cg, JSOp op,
                          ptrdiff_t off);
extern JSBool EmitAtomOp(JSContext *cx, JSParseNode *pn, JSOp op,
                         JSCodeGenerator *cg);
extern JSBool EmitAtomIndexOp(JSContext *cx, JSOp op, jsatomid atomIndex,
                              JSCodeGenerator *cg);
extern JSBool EmitElemOp(JSContext *cx, JSParseNode *pn, JSOp op,
                         JSCodeGenerator *cg);
extern JSBool EmitNumberOp(JSContext *cx, jsdouble dval, JSCodeGenerator *cg);
extern JSBool BindNameToSlot(JSContext *cx, JSTreeContext *tc, JSParseNode *pn,
                             JSBool letdecl);
extern JSBool UpdateLineNumberNotes(JSContext *cx, JSCodeGenerator *cg,
                                    JSParseNode *pn);

#ifndef EMIT_UINT16_IMM_OP
#define EMIT_UINT16_IMM_OP(op, i)                                             \
    JS_BEGIN_MACRO                                                            \
        if (js_Emit3(cx, cg, op, UINT16_HI(i), UINT16_LO(i)) < 0)             \
            return JS_FALSE;                                                  \
    JS_END_MACRO
#endif

#ifndef EMIT_ATOM_INDEX_OP
#define EMIT_ATOM_INDEX_OP(op, atomIndex)                                     \
    JS_BEGIN_MACRO                                                            \
        if (!EmitAtomIndexOp(cx, op, atomIndex, cg))                          \
            return JS_FALSE;                                                  \
    JS_END_MACRO
#endif

/* ---- ES6 expression emitters (called from js_EmitTree) ---- */

JSBool
js_EmitES6Yield(JSContext *cx, JSCodeGenerator *cg, JSParseNode *pn)
{
    if (pn->pn_kid) {
    if (!js_EmitTree(cx, cg, pn->pn_kid))
    return JS_FALSE;
    } else {
    if (js_Emit1(cx, cg, JSOP_PUSH) < 0)
    return JS_FALSE;
    }
    if (js_Emit1(cx, cg, JSOP_YIELD) < 0)
    return JS_FALSE;
    return JS_TRUE;
}


JSBool
js_EmitES6Nullish(JSContext *cx, JSCodeGenerator *cg, JSParseNode *pn)
{
    ptrdiff_t beq;

    if (!js_EmitTree(cx, cg, pn->pn_left))
    return JS_FALSE;
    if (js_Emit1(cx, cg, JSOP_DUP) < 0)
    return JS_FALSE;
    if (js_Emit1(cx, cg, JSOP_DUP) < 0)
    return JS_FALSE;
    if (js_Emit1(cx, cg, JSOP_VOID) < 0)
    return JS_FALSE;
    if (js_Emit1(cx, cg, JSOP_EQ) < 0)
    return JS_FALSE;
    beq = EmitJump(cx, cg, JSOP_IFEQ, 0);
    if (beq < 0)
    return JS_FALSE;
    if (js_Emit1(cx, cg, JSOP_POP) < 0)
    return JS_FALSE;
    if (!js_EmitTree(cx, cg, pn->pn_right))
    return JS_FALSE;
    CHECK_AND_SET_JUMP_OFFSET_AT(cx, cg, beq);
    return JS_TRUE;
}


JSBool
js_EmitES6OptChain(JSContext *cx, JSCodeGenerator *cg, JSParseNode *pn)
{
    JSParseNode *pn2;
    JSAtomListElement *ale;
    ptrdiff_t beq, jmp;

    if (pn->pn_arity == PN_NAME)
    pn2 = pn->pn_expr;
    else if (pn->pn_arity == PN_BINARY)
    pn2 = pn->pn_left;
    else
    pn2 = pn->pn_head;      /* call: callee */
    if (!js_EmitTree(cx, cg, pn2))
    return JS_FALSE;
    if (js_Emit1(cx, cg, JSOP_DUP) < 0)
    return JS_FALSE;
    if (js_Emit1(cx, cg, JSOP_DUP) < 0)
    return JS_FALSE;
    /* JSOP_VOID (not JSOP_NULL) so the obj register survives for a
    following PUSHOBJ; loose == treats null == undefined. */
    if (js_Emit1(cx, cg, JSOP_VOID) < 0)
    return JS_FALSE;
    if (js_Emit1(cx, cg, JSOP_EQ) < 0)
    return JS_FALSE;
    beq = EmitJump(cx, cg, JSOP_IFNE, 0);
    if (beq < 0)
    return JS_FALSE;
    if (pn->pn_arity == PN_NAME) {
    ale = js_IndexAtom(cx, pn->pn_atom, &cg->atomList);
    if (!ale)
    return JS_FALSE;
    EMIT_ATOM_INDEX_OP(pn->pn_op, ALE_INDEX(ale));
    } else if (pn->pn_arity == PN_BINARY) {
    if (!js_EmitTree(cx, cg, pn->pn_right))
    return JS_FALSE;
    if (js_Emit1(cx, cg, pn->pn_op) < 0)
    return JS_FALSE;
    } else {
    /* call: callee already emitted; push obj register, then args */
    uintN callArgc;
    if (js_Emit1(cx, cg, JSOP_PUSHOBJ) < 0)
    return JS_FALSE;
    for (pn2 = pn->pn_head->pn_next; pn2; pn2 = pn2->pn_next) {
    if (!js_EmitTree(cx, cg, pn2))
    return JS_FALSE;
    }
    callArgc = pn->pn_count - 1;
    if (js_Emit3(cx, cg, pn->pn_op, ARGC_HI(callArgc),
    ARGC_LO(callArgc)) < 0)
    return JS_FALSE;
    }
    jmp = EmitJump(cx, cg, JSOP_GOTO, 0);
    if (jmp < 0)
    return JS_FALSE;
    /* nullish landing: stack holds the base value; VOID replaces it
    with undefined (JSOP_VOID pops one operand and pushes undefined). */
    CHECK_AND_SET_JUMP_OFFSET_AT(cx, cg, beq);
    if (js_Emit1(cx, cg, JSOP_VOID) < 0)
    return JS_FALSE;
    CHECK_AND_SET_JUMP_OFFSET_AT(cx, cg, jmp);
    return JS_TRUE;
}


/* ---- destructuring / group-assignment decl emitters ---- */

JSBool
MaybeEmitVarDecl(JSContext *cx, JSCodeGenerator *cg, JSOp prologOp,
                 JSParseNode *pn, jsatomid *result)
{
    jsatomid atomIndex;
    JSAtomListElement *ale;

    if (pn->pn_slot >= 0) {
        atomIndex = (jsatomid) pn->pn_slot;
    } else {
        ale = js_IndexAtom(cx, pn->pn_atom, &cg->atomList);
        if (!ale)
            return JS_FALSE;
        atomIndex = ALE_INDEX(ale);
    }

    if ((js_CodeSpec[pn->pn_op].format & JOF_TYPEMASK) == JOF_CONST &&
        (!(cg->treeContext.flags & TCF_IN_FUNCTION) ||
         (cg->treeContext.flags & TCF_FUN_HEAVYWEIGHT))) {
        /*
         * Emit a prolog bytecode to predefine the variable.  For lexical 'let'
         * declarations, prologOp is the sentinel JSOP_NOP (1-byte op); never
         * pass JSOP_NOP to EMIT_ATOM_INDEX_OP or the 2-byte atom index will be
         * executed as arbitrary bytecode in the prolog.
         */
        JSOp emitOp = (prologOp == JSOP_DEFVAR || prologOp == JSOP_DEFCONST)
                      ? prologOp
                      : JSOP_DEFVAR;
        CG_SWITCH_TO_PROLOG(cg);
        if (!UpdateLineNumberNotes(cx, cg, pn))
            return JS_FALSE;
        EMIT_ATOM_INDEX_OP(emitOp, atomIndex);
        CG_SWITCH_TO_MAIN(cg);
    }

    if (result)
        *result = atomIndex;
    return JS_TRUE;
}

#if JS_HAS_DESTRUCTURING

typedef JSBool
(*DestructuringDeclEmitter)(JSContext *cx, JSCodeGenerator *cg, JSOp prologOp,
                            JSParseNode *pn);

static JSBool
EmitDestructuringDecl(JSContext *cx, JSCodeGenerator *cg, JSOp prologOp,
                      JSParseNode *pn)
{
    JS_ASSERT(pn->pn_type == TOK_NAME);
    if (!BindNameToSlot(cx, &cg->treeContext, pn, prologOp == JSOP_NOP))
        return JS_FALSE;

    JS_ASSERT(pn->pn_op != JSOP_ARGUMENTS);
    return MaybeEmitVarDecl(cx, cg, prologOp, pn, NULL);
}

JSBool
EmitDestructuringDecls(JSContext *cx, JSCodeGenerator *cg, JSOp prologOp,
                       JSParseNode *pn)
{
    JSParseNode *pn2, *pn3;
    DestructuringDeclEmitter emitter;

    if (pn->pn_type == TOK_RB) {
        for (pn2 = pn->pn_head; pn2; pn2 = pn2->pn_next) {
            if (pn2->pn_type == TOK_COMMA)
                continue;
            pn3 = (pn2->pn_type == TOK_SPREAD) ? pn2->pn_kid : pn2;
            /* RetroZilla (card 039): unwrap a default-value wrapper. */
            if (pn3->pn_type == TOK_ASSIGN && pn3->pn_op == JSOP_NOP)
                pn3 = pn3->pn_left;
            emitter = (pn3->pn_type == TOK_NAME)
                      ? EmitDestructuringDecl
                      : EmitDestructuringDecls;
            if (!emitter(cx, cg, prologOp, pn3))
                return JS_FALSE;
        }
    } else {
        JS_ASSERT(pn->pn_type == TOK_RC);
        for (pn2 = pn->pn_head; pn2; pn2 = pn2->pn_next) {
            if (pn2->pn_type == TOK_SPREAD) {
                pn3 = pn2->pn_kid;
            } else {
                JS_ASSERT(pn2->pn_type == TOK_COLON);
                pn3 = pn2->pn_right;
                /* RetroZilla (card 039): unwrap a default-value wrapper. */
                if (pn3->pn_type == TOK_ASSIGN && pn3->pn_op == JSOP_NOP)
                    pn3 = pn3->pn_left;
            }
            emitter = (pn3->pn_type == TOK_NAME)
                      ? EmitDestructuringDecl
                      : EmitDestructuringDecls;
            if (!emitter(cx, cg, prologOp, pn3))
                return JS_FALSE;
        }
    }
    return JS_TRUE;
}

static JSBool
EmitDestructuringOpsHelper(JSContext *cx, JSCodeGenerator *cg, JSParseNode *pn);

static JSBool
EmitDestructuringLHS(JSContext *cx, JSCodeGenerator *cg, JSParseNode *pn,
                     JSBool wantpop)
{
    jsuint slot;

    /* Skip any parenthesization. */
    while (pn->pn_type == TOK_RP)
        pn = pn->pn_kid;

    /*
     * Now emit the lvalue opcode sequence.  If the lvalue is a nested
     * destructuring initialiser-form, call ourselves to handle it, then
     * pop the matched value.  Otherwise emit an lvalue bytecode sequence
     * ending with a JSOP_ENUMELEM or equivalent op.
     */
    if (pn->pn_type == TOK_RB || pn->pn_type == TOK_RC) {
        if (!EmitDestructuringOpsHelper(cx, cg, pn))
            return JS_FALSE;
        if (wantpop && js_Emit1(cx, cg, JSOP_POP) < 0)
            return JS_FALSE;
    } else {
        if (pn->pn_type == TOK_NAME &&
            !BindNameToSlot(cx, &cg->treeContext, pn, JS_FALSE)) {
            return JS_FALSE;
        }

        switch (pn->pn_op) {
          case JSOP_SETNAME:
            /*
             * NB: pn is a PN_NAME node, not a PN_BINARY.  Nevertheless,
             * we want to emit JSOP_ENUMELEM, which has format JOF_ELEM.
             * So here and for JSOP_ENUMCONSTELEM, we use EmitElemOp.
             */
            if (!EmitElemOp(cx, pn, JSOP_ENUMELEM, cg))
                return JS_FALSE;
            break;

          case JSOP_SETCONST:
            if (!EmitElemOp(cx, pn, JSOP_ENUMCONSTELEM, cg))
                return JS_FALSE;
            break;

          case JSOP_SETLOCAL:
            if (wantpop) {
                slot = (jsuint) pn->pn_slot;
                EMIT_UINT16_IMM_OP(JSOP_SETLOCALPOP, slot);
                break;
            }
            /* FALL THROUGH */

          case JSOP_SETARG:
          case JSOP_SETVAR:
          case JSOP_SETGVAR:
            slot = (jsuint) pn->pn_slot;
            EMIT_UINT16_IMM_OP(pn->pn_op, slot);
            if (wantpop && js_Emit1(cx, cg, JSOP_POP) < 0)
                return JS_FALSE;
            break;

          default:
#if JS_HAS_LVALUE_RETURN || JS_HAS_XML_SUPPORT
          {
            ptrdiff_t top;

            top = CG_OFFSET(cg);
            if (!js_EmitTree(cx, cg, pn))
                return JS_FALSE;
            if (js_NewSrcNote2(cx, cg, SRC_PCBASE, CG_OFFSET(cg) - top) < 0)
                return JS_FALSE;
            if (js_Emit1(cx, cg, JSOP_ENUMELEM) < 0)
                return JS_FALSE;
            break;
          }
#endif
          case JSOP_ENUMELEM:
            JS_ASSERT(0);
        }
    }

    return JS_TRUE;
}

/*
 * Emit object-rest destructuring ({ a, ...rest } = src).
 *
 * Stack at entry holds [..., src]. Creates a new Object, copies own enumerable
 * properties from src via JSOP_SPREADPROP, deletes each explicitly matched
 * property key, and stores the resulting object into pnSpread->pn_kid.
 */
static JSBool
EmitObjectRestDestructuring(JSContext *cx, JSCodeGenerator *cg,
                            JSParseNode *pn, JSParseNode *pnSpread)
{
    JSAtomListElement *ale;
    jsuint baseSlot;
    JSParseNode *pnProp, *keyNode;

    JS_ASSERT(pn->pn_type == TOK_RC);
    JS_ASSERT(pnSpread->pn_type == TOK_SPREAD);
    JS_ASSERT(cg->stackDepth > 0);

    baseSlot = (jsuint)(cg->stackDepth - 1);

    ale = js_IndexAtom(cx, CLASS_ATOM(cx, Object), &cg->atomList);
    if (!ale)
        return JS_FALSE;
    EMIT_ATOM_INDEX_OP(JSOP_NAME, ALE_INDEX(ale));
    if (js_Emit1(cx, cg, JSOP_PUSHOBJ) < 0)
        return JS_FALSE;
    if (js_Emit1(cx, cg, JSOP_NEWINIT) < 0)
        return JS_FALSE;
    if (js_Emit1(cx, cg, JSOP_ENDINIT) < 0)
        return JS_FALSE;

    EMIT_UINT16_IMM_OP(JSOP_GETLOCAL, baseSlot);
    if (js_Emit1(cx, cg, JSOP_SPREADPROP) < 0)
        return JS_FALSE;

    for (pnProp = pn->pn_head; pnProp; pnProp = pnProp->pn_next) {
        if (pnProp->pn_type != TOK_COLON)
            continue;
        keyNode = pnProp->pn_left;
        if (js_Emit1(cx, cg, JSOP_DUP) < 0)
            return JS_FALSE;
        if (keyNode->pn_type == TOK_LB) {
            if (!js_EmitTree(cx, cg, keyNode->pn_kid))
                return JS_FALSE;
            if (js_Emit1(cx, cg, JSOP_DELELEM) < 0)
                return JS_FALSE;
        } else if (keyNode->pn_type == TOK_NUMBER) {
            if (!EmitNumberOp(cx, keyNode->pn_dval, cg))
                return JS_FALSE;
            if (js_Emit1(cx, cg, JSOP_DELELEM) < 0)
                return JS_FALSE;
        } else {
            JS_ASSERT(keyNode->pn_type == TOK_STRING ||
                      keyNode->pn_type == TOK_NAME);
            if (!EmitAtomOp(cx, keyNode, JSOP_DELPROP, cg))
                return JS_FALSE;
        }
        if (js_Emit1(cx, cg, JSOP_POP) < 0)
            return JS_FALSE;
    }

    return EmitDestructuringLHS(cx, cg, pnSpread->pn_kid, JS_TRUE);
}

/*
 * Emit array-rest destructuring ([a, b, ...rest] = src).
 *
 * Stack at entry holds [..., src]. Creates a new Array, spreads src into it
 * via JSOP_SPREADINIT, slices from |index| when index > 0, and stores the
 * resulting array into pnSpread->pn_kid.
 */
static JSBool
EmitArrayRestDestructuring(JSContext *cx, JSCodeGenerator *cg,
                           JSParseNode *pnSpread, jsuint index)
{
    JSAtomListElement *ale;
    JSAtom *sliceAtom;
    jsuint baseSlot;

    JS_ASSERT(pnSpread->pn_type == TOK_SPREAD);
    JS_ASSERT(cg->stackDepth > 0);

    baseSlot = (jsuint)(cg->stackDepth - 1);

    ale = js_IndexAtom(cx, CLASS_ATOM(cx, Array), &cg->atomList);
    if (!ale)
        return JS_FALSE;
    EMIT_ATOM_INDEX_OP(JSOP_NAME, ALE_INDEX(ale));
    if (js_Emit1(cx, cg, JSOP_PUSHOBJ) < 0)
        return JS_FALSE;
    if (js_Emit1(cx, cg, JSOP_NEWINIT) < 0)
        return JS_FALSE;
    if (js_Emit1(cx, cg, JSOP_ENDINIT) < 0)
        return JS_FALSE;

    EMIT_UINT16_IMM_OP(JSOP_GETLOCAL, baseSlot);
    if (js_Emit1(cx, cg, JSOP_SPREADINIT) < 0)
        return JS_FALSE;

    if (index > 0) {
        sliceAtom = js_Atomize(cx, "slice", 5, 0);
        if (!sliceAtom)
            return JS_FALSE;
        ale = js_IndexAtom(cx, sliceAtom, &cg->atomList);
        if (!ale)
            return JS_FALSE;
        EMIT_ATOM_INDEX_OP(JSOP_GETPROP, ALE_INDEX(ale));
        if (js_Emit1(cx, cg, JSOP_PUSHOBJ) < 0)
            return JS_FALSE;
        if (!EmitNumberOp(cx, (jsdouble)index, cg))
            return JS_FALSE;
        if (js_Emit3(cx, cg, JSOP_CALL, 0, 1) < 0)
            return JS_FALSE;
    }

    return EmitDestructuringLHS(cx, cg, pnSpread->pn_kid, JS_TRUE);
}

/*
 * Recursive helper for EmitDestructuringOps.
 *
 * Given a value to destructure on the stack, walk over an object or array
 * initialiser at pn, emitting bytecodes to match property values and store
 * them in the lvalues identified by the matched property names.
 */
static JSBool
EmitDestructuringOpsHelper(JSContext *cx, JSCodeGenerator *cg, JSParseNode *pn)
{
    jsuint index;
    JSParseNode *pn2, *pn3;
    JSBool doElemOp;
    ptrdiff_t defbeq;         /* RetroZilla (card 039) */

#ifdef DEBUG
    intN stackDepth = cg->stackDepth;
    JS_ASSERT(stackDepth != 0);
    JS_ASSERT(pn->pn_arity == PN_LIST);
    JS_ASSERT(pn->pn_type == TOK_RB || pn->pn_type == TOK_RC);
#endif

    if (pn->pn_count == 0) {
        /* Emit a DUP;POP sequence for the decompiler. */
        return js_Emit1(cx, cg, JSOP_DUP) >= 0 &&
               js_Emit1(cx, cg, JSOP_POP) >= 0;
    }

    index = 0;
    for (pn2 = pn->pn_head; pn2; pn2 = pn2->pn_next) {
        if (pn2->pn_type == TOK_SPREAD) {
            if (pn->pn_type == TOK_RC) {
                if (!EmitObjectRestDestructuring(cx, cg, pn, pn2))
                    return JS_FALSE;
                JS_ASSERT(cg->stackDepth == stackDepth);
            } else {
                JS_ASSERT(pn->pn_type == TOK_RB);
                if (!EmitArrayRestDestructuring(cx, cg, pn2, index))
                    return JS_FALSE;
                JS_ASSERT(cg->stackDepth == stackDepth);
            }
            continue;
        }
        /*
         * Duplicate the value being destructured to use as a reference base.
         */
        if (js_Emit1(cx, cg, JSOP_DUP) < 0)
            return JS_FALSE;

        /*
         * Now push the property name currently being matched, which is either
         * the array initialiser's current index, or the current property name
         * "label" on the left of a colon in the object initialiser.  Set pn3
         * to the lvalue node, which is in the value-initializing position.
         */
        doElemOp = JS_TRUE;
        if (pn->pn_type == TOK_RB) {
            if (!EmitNumberOp(cx, index, cg))
                return JS_FALSE;
            pn3 = pn2;
        } else {
            JS_ASSERT(pn->pn_type == TOK_RC);
            JS_ASSERT(pn2->pn_type == TOK_COLON);
            pn3 = pn2->pn_left;
            if (pn3->pn_type == TOK_LB) {
                /* ES6 computed property key in object destructuring: {[expr]: x} */
                if (!js_EmitTree(cx, cg, pn3->pn_kid))
                    return JS_FALSE;
            } else if (pn3->pn_type == TOK_NUMBER) {
                /*
                 * If we are emitting an object destructuring initialiser,
                 * annotate the index op with SRC_INITPROP so we know we are
                 * not decompiling an array initialiser.
                 */
                if (js_NewSrcNote(cx, cg, SRC_INITPROP) < 0)
                    return JS_FALSE;
                if (!EmitNumberOp(cx, pn3->pn_dval, cg))
                    return JS_FALSE;
            } else {
                JS_ASSERT(pn3->pn_type == TOK_STRING ||
                          pn3->pn_type == TOK_NAME);
                if (!EmitAtomOp(cx, pn3, JSOP_GETPROP, cg))
                    return JS_FALSE;
                doElemOp = JS_FALSE;
            }
            pn3 = pn2->pn_right;
        }

        if (doElemOp) {
            /*
             * Ok, get the value of the matching property name.  This leaves
             * that value on top of the value being destructured, so the stack
             * is one deeper than when we started.
             */
            if (js_Emit1(cx, cg, JSOP_GETELEM) < 0)
                return JS_FALSE;
            JS_ASSERT(cg->stackDepth == stackDepth + 1);
        }

        /* RetroZilla (card 039): element with a default value (a = d).
           Stack holds [base, value]; replace value with the default only
           when value === undefined (strict). */
        if (pn3->pn_type == TOK_ASSIGN && pn3->pn_op == JSOP_NOP) {
            if (js_Emit1(cx, cg, JSOP_DUP) < 0)
                return JS_FALSE;
            if (js_Emit1(cx, cg, JSOP_DUP) < 0)
                return JS_FALSE;
            if (js_Emit1(cx, cg, JSOP_VOID) < 0)
                return JS_FALSE;
            if (js_Emit1(cx, cg, JSOP_NEW_EQ) < 0)
                return JS_FALSE;
            defbeq = EmitJump(cx, cg, JSOP_IFEQ, 0);
            if (defbeq < 0)
                return JS_FALSE;
            if (js_Emit1(cx, cg, JSOP_POP) < 0)
                return JS_FALSE;
            if (!js_EmitTree(cx, cg, pn3->pn_right))
                return JS_FALSE;
            CHECK_AND_SET_JUMP_OFFSET_AT(cx, cg, defbeq);
            pn3 = pn3->pn_left;
        }

        /* Nullary comma node makes a hole in the array destructurer. */
        if (pn3->pn_type == TOK_COMMA && pn3->pn_arity == PN_NULLARY) {
            JS_ASSERT(pn->pn_type == TOK_RB);
            JS_ASSERT(pn2 == pn3);
            if (js_Emit1(cx, cg, JSOP_POP) < 0)
                return JS_FALSE;
        } else {
            if (!EmitDestructuringLHS(cx, cg, pn3, JS_TRUE))
                return JS_FALSE;
        }

        JS_ASSERT(cg->stackDepth == stackDepth);
        ++index;
    }

    return JS_TRUE;
}

static ptrdiff_t
OpToDeclType(JSOp op)
{
    switch (op) {
      case JSOP_NOP:
        return SRC_DECL_LET;
      case JSOP_DEFCONST:
        return SRC_DECL_CONST;
      case JSOP_DEFVAR:
        return SRC_DECL_VAR;
      default:
        return SRC_DECL_NONE;
    }
}

JSBool
EmitDestructuringOps(JSContext *cx, JSCodeGenerator *cg, JSOp declOp,
                     JSParseNode *pn)
{
    /*
     * If we're called from a variable declaration, help the decompiler by
     * annotating the first JSOP_DUP that EmitDestructuringOpsHelper emits.
     * If the destructuring initialiser is empty, our helper will emit a
     * JSOP_DUP followed by a JSOP_POP for the decompiler.
     */
    if (js_NewSrcNote2(cx, cg, SRC_DESTRUCT, OpToDeclType(declOp)) < 0)
        return JS_FALSE;

    /*
     * Call our recursive helper to emit the destructuring assignments and
     * related stack manipulations.
     */
    return EmitDestructuringOpsHelper(cx, cg, pn);
}

static JSBool
EmitGroupAssignment(JSContext *cx, JSCodeGenerator *cg, JSOp declOp,
                    JSParseNode *lhs, JSParseNode *rhs)
{
    jsuint depth, limit, slot;
    JSParseNode *pn;

    depth = limit = (uintN) cg->stackDepth;
    for (pn = rhs->pn_head; pn; pn = pn->pn_next) {
        if (limit == JS_BIT(16)) {
            js_ReportCompileErrorNumber(cx, rhs,
                                        JSREPORT_PN | JSREPORT_ERROR,
                                        JSMSG_ARRAY_INIT_TOO_BIG);
            return JS_FALSE;
        }

        if (pn->pn_type == TOK_COMMA) {
            if (js_Emit1(cx, cg, JSOP_PUSH) < 0)
                return JS_FALSE;
        } else {
            JS_ASSERT(pn->pn_type != TOK_DEFSHARP);
            if (!js_EmitTree(cx, cg, pn))
                return JS_FALSE;
        }
        ++limit;
    }

    if (js_NewSrcNote2(cx, cg, SRC_GROUPASSIGN, OpToDeclType(declOp)) < 0)
        return JS_FALSE;

    slot = depth;
    for (pn = lhs->pn_head; pn; pn = pn->pn_next) {
        if (slot < limit) {
            EMIT_UINT16_IMM_OP(JSOP_GETLOCAL, slot);
        } else {
            if (js_Emit1(cx, cg, JSOP_PUSH) < 0)
                return JS_FALSE;
        }
        if (pn->pn_type == TOK_COMMA && pn->pn_arity == PN_NULLARY) {
            if (js_Emit1(cx, cg, JSOP_POP) < 0)
                return JS_FALSE;
        } else {
            if (!EmitDestructuringLHS(cx, cg, pn, pn->pn_next != NULL))
                return JS_FALSE;
        }
        ++slot;
    }

    EMIT_UINT16_IMM_OP(JSOP_SETSP, (jsatomid)depth);
    cg->stackDepth = (uintN) depth;
    return JS_TRUE;
}

/*
 * Helper called with pop out param initialized to a JSOP_POP* opcode.  If we
 * can emit a group assignment sequence, which results in 0 stack depth delta,
 * we set *pop to JSOP_NOP so callers can veto emitting pn followed by a pop.
 */
JSBool
MaybeEmitGroupAssignment(JSContext *cx, JSCodeGenerator *cg, JSOp declOp,
                         JSParseNode *pn, JSOp *pop)
{
    JSParseNode *lhs, *rhs, *lhs2;

    JS_ASSERT(pn->pn_type == TOK_ASSIGN);
    JS_ASSERT(*pop == JSOP_POP || *pop == JSOP_POPV);
    lhs = pn->pn_left;
    rhs = pn->pn_right;
    /* RetroZilla (card 039): defaults need the general destructuring path. */
    if (lhs->pn_type == TOK_RB) {
        for (lhs2 = lhs->pn_head; lhs2; lhs2 = lhs2->pn_next) {
            if (lhs2->pn_type == TOK_ASSIGN && lhs2->pn_op == JSOP_NOP)
                return JS_TRUE;
        }
    }
    if (lhs->pn_type == TOK_RB && rhs->pn_type == TOK_RB &&
        lhs->pn_count <= rhs->pn_count &&
        (rhs->pn_count == 0 ||
         rhs->pn_head->pn_type != TOK_DEFSHARP)) {
        if (!EmitGroupAssignment(cx, cg, declOp, lhs, rhs))
            return JS_FALSE;
        *pop = JSOP_NOP;
    }
    return JS_TRUE;
}

#endif /* JS_HAS_DESTRUCTURING */
