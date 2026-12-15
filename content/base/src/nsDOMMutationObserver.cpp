/* -*- Mode: C++; tab-width: 2; indent-tabs-mode: nil; c-basic-offset: 2 -*- */
/* ***** BEGIN LICENSE BLOCK *****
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
 * The Original Code is RetroZilla.
 *
 * The Initial Developer of the Original Code is
 * Netscape Communications Corporation.
 * Portions created by the Initial Developer are Copyright (C) 2026
 * the Initial Developer. All Rights Reserved.
 *
 * ***** END LICENSE BLOCK ***** */

/* RetroZilla (card 202): native C++98 MutationObserver backed by
 * nsStubDocumentObserver (nsIDocumentObserver) and SpiderMonkey's
 * native JS_EnqueueMicrotask (js/src/jspromise.h). Strict VC6-safe C++98. */

#include "nsDOMMutationObserver.h"
#include "nsStubDocumentObserver.h"
#include "nsIDocument.h"
#include "nsIContent.h"
#include "nsIAtom.h"
#include "nsIDOMNode.h"
#include "nsIDOMMutationEvent.h"
#include "nsIScriptGlobalObject.h"
#include "nsIScriptContext.h"
#include "nsIXPConnect.h"
#include "nsIJSContextStack.h"
#include "nsIWeakReference.h"
#include "nsIWeakReferenceUtils.h"
#include "nsCOMPtr.h"
#include "nsServiceManagerUtils.h"
#include "nsString.h"
#include "nsVoidArray.h"
#include "jsapi.h"
#include "jspromise.h"

struct RZAttrSnapshot {
  nsIContent* content;
  nsIAtom* attr;
  nsString value;
};

struct RZMutationRecordData {
  nsCString type;
  nsCOMPtr<nsIContent> target;
  nsVoidArray addedNodes;   /* nsIContent* (AddRef'd) */
  nsVoidArray removedNodes; /* nsIContent* (AddRef'd) */
  nsString attrName;
  PRBool hasOldValue;
  nsString oldValue;

  RZMutationRecordData() : hasOldValue(PR_FALSE) {}
  ~RZMutationRecordData() {
    PRInt32 i;
    for (i = 0; i < addedNodes.Count(); i++) {
      nsIContent* c = (nsIContent*)addedNodes.ElementAt(i);
      NS_IF_RELEASE(c);
    }
    for (i = 0; i < removedNodes.Count(); i++) {
      nsIContent* c = (nsIContent*)removedNodes.ElementAt(i);
      NS_IF_RELEASE(c);
    }
  }
};

class RZMutationObserver;

class RZDocObserver : public nsStubDocumentObserver {
public:
  NS_DECL_ISUPPORTS

  RZDocObserver(RZMutationObserver* aOwner, nsIDocument* aDoc,
                nsIContent* aTarget)
    : mOwner(aOwner),
      mDocWeak(do_GetWeakReference(aDoc)),
      mTarget(aTarget),
      mChildList(PR_FALSE),
      mAttributes(PR_FALSE),
      mAttrOldValue(PR_FALSE),
      mCharData(PR_FALSE),
      mSubtree(PR_FALSE)
  {
  }

  virtual ~RZDocObserver() {
    ClearSnapshots();
    PRInt32 i;
    for (i = 0; i < mAttrFilter.Count(); i++) {
      delete (nsString*)mAttrFilter.ElementAt(i);
    }
    mAttrFilter.Clear();
  }

  void ClearSnapshots() {
    PRInt32 i;
    for (i = 0; i < mSnapshots.Count(); i++) {
      delete (RZAttrSnapshot*)mSnapshots.ElementAt(i);
    }
    mSnapshots.Clear();
  }

  void SnapshotElement(nsIContent* aContent, PRBool aSubtree) {
    if (!aContent) return;
    PRUint32 count = aContent->GetAttrCount();
    PRUint32 i;
    for (i = 0; i < count; i++) {
      PRInt32 nsID = 0;
      nsIAtom* local = nsnull;
      nsIAtom* prefix = nsnull;
      if (NS_FAILED(aContent->GetAttrNameAt(i, &nsID, &local, &prefix)) || !local) {
        continue;
      }
      nsAutoString val;
      aContent->GetAttr(nsID, local, val);
      RZAttrSnapshot* snap = new RZAttrSnapshot();
      if (snap) {
        snap->content = aContent;
        snap->attr = local;
        snap->value = val;
        mSnapshots.AppendElement(snap);
      }
    }
    if (aSubtree) {
      PRUint32 childCount = aContent->GetChildCount();
      PRUint32 c;
      for (c = 0; c < childCount; c++) {
        SnapshotElement(aContent->GetChildAt(c), PR_TRUE);
      }
    }
  }

  void Detach() {
    mOwner = nsnull;
    nsCOMPtr<nsIDocument> doc = do_QueryReferent(mDocWeak);
    if (doc) {
      doc->RemoveObserver(this);
    }
    mDocWeak = nsnull;
    mTarget = nsnull;
    ClearSnapshots();
  }

  virtual void AttributeChanged(nsIDocument* aDocument,
                                nsIContent* aContent,
                                PRInt32 aNameSpaceID,
                                nsIAtom* aAttribute,
                                PRInt32 aModType);
  virtual void ContentAppended(nsIDocument* aDocument,
                               nsIContent* aContainer,
                               PRInt32 aNewIndexInContainer);
  virtual void ContentInserted(nsIDocument* aDocument,
                               nsIContent* aContainer,
                               nsIContent* aChild,
                               PRInt32 aIndexInContainer);
  virtual void ContentRemoved(nsIDocument* aDocument,
                              nsIContent* aContainer,
                              nsIContent* aChild,
                              PRInt32 aIndexInContainer);
  virtual void CharacterDataChanged(nsIDocument* aDocument,
                                    nsIContent* aContent,
                                    PRBool aAppend);

  RZMutationObserver* mOwner;
  nsWeakPtr mDocWeak;
  nsCOMPtr<nsIContent> mTarget;
  PRBool mChildList;
  PRBool mAttributes;
  PRBool mAttrOldValue;
  PRBool mCharData;
  PRBool mSubtree;
  nsVoidArray mAttrFilter; /* nsString* */
  nsVoidArray mSnapshots;  /* RZAttrSnapshot* */
};

NS_IMPL_ISUPPORTS1(RZDocObserver, nsIDocumentObserver)

class RZMutationObserver {
public:
  JSObject* mSelfObj;
  jsval mCallback;
  JSContext* mCx;
  nsVoidArray mObserved; /* RZDocObserver* (AddRef'd) */
  nsVoidArray mRecords;  /* RZMutationRecordData* */
  PRBool mScheduled;
  PRBool mDisconnected;
  PRBool mSelfRooted;

  RZMutationObserver(JSContext* aCx, JSObject* aSelf, jsval aCb)
    : mSelfObj(aSelf),
      mCallback(aCb),
      mCx(aCx),
      mScheduled(PR_FALSE),
      mDisconnected(PR_FALSE),
      mSelfRooted(PR_FALSE)
  {
  }

  ~RZMutationObserver() {
    DisconnectAll();
    ClearRecords();
  }

  void ClearRecords() {
    PRInt32 i;
    for (i = 0; i < mRecords.Count(); i++) {
      delete (RZMutationRecordData*)mRecords.ElementAt(i);
    }
    mRecords.Clear();
  }

  void DisconnectAll() {
    PRInt32 i;
    for (i = 0; i < mObserved.Count(); i++) {
      RZDocObserver* obs = (RZDocObserver*)mObserved.ElementAt(i);
      if (obs) {
        obs->Detach();
        NS_RELEASE(obs);
      }
    }
    mObserved.Clear();
  }

  void EnqueueRecord(RZMutationRecordData* aRec);
};

static JSBool
MO_MicrotaskRunner(JSContext* aCx, JSObject* aObj, uintN aArgc,
                   jsval* aArgv, jsval* aRval);

static JSObject*
WrapContentToJS(JSContext* aCx, nsIContent* aContent)
{
  if (!aCx || !aContent) return nsnull;
  nsCOMPtr<nsIXPConnect> xpc = do_GetService(nsIXPConnect::GetCID());
  if (!xpc) return nsnull;
  nsCOMPtr<nsIDOMNode> node = do_QueryInterface(aContent);
  if (!node) return nsnull;
  JSObject* global = JS_GetGlobalObject(aCx);
  if (!global) return nsnull;
  nsCOMPtr<nsIXPConnectJSObjectHolder> holder;
  if (NS_FAILED(xpc->WrapNative(aCx, global, node, NS_GET_IID(nsIDOMNode),
                                getter_AddRefs(holder))) || !holder) {
    return nsnull;
  }
  JSObject* jsObj = nsnull;
  holder->GetJSObject(&jsObj);
  return jsObj;
}

static JSObject*
BuildRecordsArray(JSContext* aCx, RZMutationObserver* aMO)
{
  if (!JS_EnterLocalRootScope(aCx)) {
    aMO->ClearRecords();
    return nsnull;
  }
  JSObject* arr = JS_NewArrayObject(aCx, 0, nsnull);
  if (!arr) {
    JS_LeaveLocalRootScope(aCx);
    aMO->ClearRecords();
    return nsnull;
  }
  PRInt32 i;
  for (i = 0; i < aMO->mRecords.Count(); i++) {
    RZMutationRecordData* r = (RZMutationRecordData*)aMO->mRecords.ElementAt(i);
    JSObject* rec = JS_NewObject(aCx, nsnull, nsnull, nsnull);
    if (!rec) break;

    JSString* typeStr = JS_NewStringCopyZ(aCx, r->type.get());
    jsval tv = typeStr ? STRING_TO_JSVAL(typeStr) : JSVAL_NULL;
    JS_SetProperty(aCx, rec, "type", &tv);

    JSObject* targetObj = WrapContentToJS(aCx, r->target);
    jsval targetVal = targetObj ? OBJECT_TO_JSVAL(targetObj) : JSVAL_NULL;
    JS_SetProperty(aCx, rec, "target", &targetVal);

    JSObject* addedArr = JS_NewArrayObject(aCx, 0, nsnull);
    if (addedArr) {
      PRInt32 j;
      for (j = 0; j < r->addedNodes.Count(); j++) {
        JSObject* n = WrapContentToJS(aCx, (nsIContent*)r->addedNodes.ElementAt(j));
        jsval nv = n ? OBJECT_TO_JSVAL(n) : JSVAL_NULL;
        JS_SetElement(aCx, addedArr, (jsint)j, &nv);
      }
      jsval av = OBJECT_TO_JSVAL(addedArr);
      JS_SetProperty(aCx, rec, "addedNodes", &av);
    }

    JSObject* removedArr = JS_NewArrayObject(aCx, 0, nsnull);
    if (removedArr) {
      PRInt32 j;
      for (j = 0; j < r->removedNodes.Count(); j++) {
        JSObject* n = WrapContentToJS(aCx, (nsIContent*)r->removedNodes.ElementAt(j));
        jsval nv = n ? OBJECT_TO_JSVAL(n) : JSVAL_NULL;
        JS_SetElement(aCx, removedArr, (jsint)j, &nv);
      }
      jsval rv = OBJECT_TO_JSVAL(removedArr);
      JS_SetProperty(aCx, rec, "removedNodes", &rv);
    }

    jsval attrVal = JSVAL_NULL;
    if (!r->attrName.IsEmpty()) {
      JSString* as = JS_NewUCStringCopyN(
        aCx, NS_REINTERPRET_CAST(const jschar*, r->attrName.get()),
        r->attrName.Length());
      if (as) attrVal = STRING_TO_JSVAL(as);
    }
    JS_SetProperty(aCx, rec, "attributeName", &attrVal);

    jsval nullVal = JSVAL_NULL;
    JS_SetProperty(aCx, rec, "attributeNamespace", &nullVal);
    JS_SetProperty(aCx, rec, "previousSibling", &nullVal);
    JS_SetProperty(aCx, rec, "nextSibling", &nullVal);

    jsval oldVal = JSVAL_NULL;
    if (r->hasOldValue) {
      JSString* os = JS_NewUCStringCopyN(
        aCx, NS_REINTERPRET_CAST(const jschar*, r->oldValue.get()),
        r->oldValue.Length());
      if (os) oldVal = STRING_TO_JSVAL(os);
    }
    JS_SetProperty(aCx, rec, "oldValue", &oldVal);

    jsval recVal = OBJECT_TO_JSVAL(rec);
    JS_SetElement(aCx, arr, (jsint)i, &recVal);
  }
  aMO->ClearRecords();
  JS_LeaveLocalRootScopeWithResult(aCx, OBJECT_TO_JSVAL(arr));
  return arr;
}

void
RZMutationObserver::EnqueueRecord(RZMutationRecordData* aRec)
{
  if (!aRec) return;
  if (mDisconnected) {
    delete aRec;
    return;
  }
  mRecords.AppendElement(aRec);
  if (!mScheduled && mCx) {
    JSFunction* fn = JS_NewFunction(mCx, MO_MicrotaskRunner, 1, 0,
                                    nsnull, "rzMODeliver");
    if (fn) {
      JSObject* fnObj = JS_GetFunctionObject(fn);
      if (fnObj) {
        if (!mSelfRooted) {
          if (JS_AddNamedRoot(mCx, &mSelfObj, "RZMutationObserver")) {
            mSelfRooted = PR_TRUE;
          }
        }
        mScheduled = PR_TRUE;
        if (!JS_EnqueueMicrotask(mCx, OBJECT_TO_JSVAL(fnObj),
                                 OBJECT_TO_JSVAL(mSelfObj), JSVAL_VOID)) {
          mScheduled = PR_FALSE;
          if (mSelfRooted) {
            JS_RemoveRoot(mCx, &mSelfObj);
            mSelfRooted = PR_FALSE;
          }
        }
      }
    }
  }
}

static PRBool
MatchesTarget(nsIContent* aNode, nsIContent* aTarget, PRBool aSubtree)
{
  if (!aNode || !aTarget) return PR_FALSE;
  if (aNode == aTarget) return PR_TRUE;
  if (!aSubtree) return PR_FALSE;
  nsIContent* cur = aNode->GetParent();
  while (cur) {
    if (cur == aTarget) return PR_TRUE;
    cur = cur->GetParent();
  }
  return PR_FALSE;
}

void
RZDocObserver::AttributeChanged(nsIDocument* aDocument,
                                nsIContent* aContent,
                                PRInt32 aNameSpaceID,
                                nsIAtom* aAttribute,
                                PRInt32 aModType)
{
  if (!mOwner || !mAttributes || !aContent || !aAttribute) return;
  if (!MatchesTarget(aContent, mTarget, mSubtree)) return;

  nsAutoString attrStr;
  aAttribute->ToString(attrStr);

  if (mAttrFilter.Count() > 0) {
    PRBool found = PR_FALSE;
    PRInt32 i;
    for (i = 0; i < mAttrFilter.Count(); i++) {
      nsString* f = (nsString*)mAttrFilter.ElementAt(i);
      if (f && f->Equals(attrStr)) {
        found = PR_TRUE;
        break;
      }
    }
    if (!found) return;
  }

  nsAutoString newVal;
  PRBool hasNew = (aModType != nsIDOMMutationEvent::REMOVAL) &&
                  aContent->HasAttr(aNameSpaceID, aAttribute);
  if (hasNew) {
    aContent->GetAttr(aNameSpaceID, aAttribute, newVal);
  }

  RZAttrSnapshot* snap = nsnull;
  PRInt32 snapIdx = -1;
  PRInt32 i;
  for (i = 0; i < mSnapshots.Count(); i++) {
    RZAttrSnapshot* s = (RZAttrSnapshot*)mSnapshots.ElementAt(i);
    if (s && s->content == aContent && s->attr == aAttribute) {
      snap = s;
      snapIdx = i;
      break;
    }
  }

  nsAutoString prevVal;
  PRBool hadPrev = (snap != nsnull);
  if (hadPrev) {
    prevVal = snap->value;
  }

  if (hasNew) {
    if (snap) {
      snap->value = newVal;
    } else {
      RZAttrSnapshot* ns = new RZAttrSnapshot();
      if (ns) {
        ns->content = aContent;
        ns->attr = aAttribute;
        ns->value = newVal;
        mSnapshots.AppendElement(ns);
      }
    }
  } else if (snapIdx >= 0) {
    mSnapshots.RemoveElementAt(snapIdx);
    delete snap;
  }

  RZMutationRecordData* rec = new RZMutationRecordData();
  if (!rec) return;
  rec->type.AssignLiteral("attributes");
  rec->target = aContent;
  rec->attrName = attrStr;
  if (mAttrOldValue && hadPrev) {
    rec->hasOldValue = PR_TRUE;
    rec->oldValue = prevVal;
  }
  mOwner->EnqueueRecord(rec);
}

void
RZDocObserver::ContentAppended(nsIDocument* aDocument,
                               nsIContent* aContainer,
                               PRInt32 aNewIndexInContainer)
{
  if (!mOwner || !mChildList || !aContainer) return;
  if (!MatchesTarget(aContainer, mTarget, mSubtree)) return;

  PRInt32 count = (PRInt32)aContainer->GetChildCount();
  if (aNewIndexInContainer >= count) return;

  RZMutationRecordData* rec = new RZMutationRecordData();
  if (!rec) return;
  rec->type.AssignLiteral("childList");
  rec->target = aContainer;
  PRInt32 i;
  for (i = aNewIndexInContainer; i < count; i++) {
    nsIContent* child = aContainer->GetChildAt(i);
    if (child) {
      NS_ADDREF(child);
      rec->addedNodes.AppendElement(child);
    }
  }
  mOwner->EnqueueRecord(rec);
}

void
RZDocObserver::ContentInserted(nsIDocument* aDocument,
                               nsIContent* aContainer,
                               nsIContent* aChild,
                               PRInt32 aIndexInContainer)
{
  if (!mOwner || !mChildList || !aContainer || !aChild) return;
  if (!MatchesTarget(aContainer, mTarget, mSubtree)) return;

  RZMutationRecordData* rec = new RZMutationRecordData();
  if (!rec) return;
  rec->type.AssignLiteral("childList");
  rec->target = aContainer;
  NS_ADDREF(aChild);
  rec->addedNodes.AppendElement(aChild);
  mOwner->EnqueueRecord(rec);
}

void
RZDocObserver::ContentRemoved(nsIDocument* aDocument,
                              nsIContent* aContainer,
                              nsIContent* aChild,
                              PRInt32 aIndexInContainer)
{
  if (!mOwner || !mChildList || !aContainer || !aChild) return;
  if (!MatchesTarget(aContainer, mTarget, mSubtree)) return;

  RZMutationRecordData* rec = new RZMutationRecordData();
  if (!rec) return;
  rec->type.AssignLiteral("childList");
  rec->target = aContainer;
  NS_ADDREF(aChild);
  rec->removedNodes.AppendElement(aChild);
  mOwner->EnqueueRecord(rec);
}

void
RZDocObserver::CharacterDataChanged(nsIDocument* aDocument,
                                    nsIContent* aContent,
                                    PRBool aAppend)
{
  if (!mOwner || !mCharData || !aContent) return;
  if (!MatchesTarget(aContent, mTarget, mSubtree)) return;

  RZMutationRecordData* rec = new RZMutationRecordData();
  if (!rec) return;
  rec->type.AssignLiteral("characterData");
  rec->target = aContent;
  mOwner->EnqueueRecord(rec);
}

static void
MO_Finalize(JSContext* aCx, JSObject* aObj)
{
  RZMutationObserver* mo = (RZMutationObserver*)JS_GetPrivate(aCx, aObj);
  if (mo) {
    delete mo;
  }
}

static uint32
MO_Mark(JSContext* aCx, JSObject* aObj, void* aArg)
{
  RZMutationObserver* mo = (RZMutationObserver*)JS_GetPrivate(aCx, aObj);
  if (mo && !mo->mDisconnected && !JSVAL_IS_PRIMITIVE(mo->mCallback)) {
    JS_MarkGCThing(aCx, JSVAL_TO_GCTHING(mo->mCallback), "RZMOCallback", aArg);
  }
  return 0;
}

static JSClass sMutationObserverClass = {
  "MutationObserver",
  JSCLASS_HAS_PRIVATE,
  JS_PropertyStub, JS_PropertyStub, JS_PropertyStub, JS_PropertyStub,
  JS_EnumerateStub, JS_ResolveStub, JS_ConvertStub, MO_Finalize,
  nsnull, nsnull, nsnull, nsnull, nsnull, nsnull,
  MO_Mark, nsnull
};

static JSBool
MO_MicrotaskRunner(JSContext* aCx, JSObject* aObj, uintN aArgc,
                   jsval* aArgv, jsval* aRval)
{
  *aRval = JSVAL_VOID;
  if (aArgc < 1 || !JSVAL_IS_OBJECT(aArgv[0]) || JSVAL_IS_NULL(aArgv[0])) {
    return JS_TRUE;
  }
  JSObject* moObj = JSVAL_TO_OBJECT(aArgv[0]);
  RZMutationObserver* mo =
    (RZMutationObserver*)JS_GetInstancePrivate(aCx, moObj, &sMutationObserverClass, nsnull);
  if (!mo) return JS_TRUE;

  mo->mScheduled = PR_FALSE;
  if (mo->mSelfRooted) {
    JS_RemoveRoot(aCx, &mo->mSelfObj);
    mo->mSelfRooted = PR_FALSE;
  }
  if (!mo->mDisconnected && mo->mRecords.Count() > 0) {
    JSObject* arr = BuildRecordsArray(aCx, mo);
    if (arr) {
      jsval args[2];
      args[0] = OBJECT_TO_JSVAL(arr);
      args[1] = OBJECT_TO_JSVAL(mo->mSelfObj);
      jsval rval = JSVAL_VOID;
      JS_CallFunctionValue(aCx, mo->mSelfObj, mo->mCallback, 2, args, &rval);
    }
  }
  return JS_TRUE;
}

static JSBool
MO_Ctor(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  if (!JS_IsConstructing(aCx)) {
    JS_ReportError(aCx, "TypeError: MutationObserver constructor requires new");
    return JS_FALSE;
  }
  if (aArgc < 1 || !JSVAL_IS_OBJECT(aArgv[0]) || JSVAL_IS_NULL(aArgv[0]) ||
      !JS_ObjectIsFunction(aCx, JSVAL_TO_OBJECT(aArgv[0]))) {
    JS_ReportError(aCx, "TypeError: MutationObserver callback must be a function");
    return JS_FALSE;
  }
  RZMutationObserver* mo = new RZMutationObserver(aCx, aObj, aArgv[0]);
  if (!mo) {
    JS_ReportOutOfMemory(aCx);
    return JS_FALSE;
  }
  JS_SetPrivate(aCx, aObj, mo);
  *aRval = OBJECT_TO_JSVAL(aObj);
  return JS_TRUE;
}

static PRBool
GetBoolOption(JSContext* aCx, JSObject* aOpts, const char* aName)
{
  jsval v = JSVAL_VOID;
  JSBool b = JS_FALSE;
  if (JS_GetProperty(aCx, aOpts, aName, &v) && !JSVAL_IS_VOID(v)) {
    JS_ValueToBoolean(aCx, v, &b);
  }
  return b ? PR_TRUE : PR_FALSE;
}

static JSBool
MO_Observe(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  RZMutationObserver* mo =
    (RZMutationObserver*)JS_GetInstancePrivate(aCx, aObj, &sMutationObserverClass, nsnull);
  if (!mo) return JS_FALSE;
  if (aArgc < 1 || !JSVAL_IS_OBJECT(aArgv[0]) || JSVAL_IS_NULL(aArgv[0])) {
    *aRval = JSVAL_VOID;
    return JS_TRUE;
  }

  nsCOMPtr<nsIXPConnect> xpc = do_GetService(nsIXPConnect::GetCID());
  if (!xpc) return JS_FALSE;
  nsCOMPtr<nsIXPConnectWrappedNative> wn;
  if (NS_FAILED(xpc->GetWrappedNativeOfJSObject(
        aCx, JSVAL_TO_OBJECT(aArgv[0]), getter_AddRefs(wn))) || !wn) {
    JS_ReportError(aCx, "TypeError: MutationObserver.observe target must be a Node");
    return JS_FALSE;
  }
  nsCOMPtr<nsIContent> target = do_QueryInterface(wn->Native());
  if (!target) {
    JS_ReportError(aCx, "TypeError: MutationObserver.observe target must be a Node");
    return JS_FALSE;
  }
  nsIDocument* doc = target->GetCurrentDoc();
  if (!doc) {
    doc = target->GetOwnerDoc();
  }
  if (!doc) {
    *aRval = JSVAL_VOID;
    return JS_TRUE;
  }

  mo->mDisconnected = PR_FALSE;
  RZDocObserver* docObs = new RZDocObserver(mo, doc, target);
  if (!docObs) {
    JS_ReportOutOfMemory(aCx);
    return JS_FALSE;
  }
  NS_ADDREF(docObs);

  if (aArgc >= 2 && JSVAL_IS_OBJECT(aArgv[1]) && !JSVAL_IS_NULL(aArgv[1])) {
    JSObject* opts = JSVAL_TO_OBJECT(aArgv[1]);
    docObs->mChildList = GetBoolOption(aCx, opts, "childList");
    docObs->mAttributes = GetBoolOption(aCx, opts, "attributes");
    docObs->mAttrOldValue = GetBoolOption(aCx, opts, "attributeOldValue");
    docObs->mCharData = GetBoolOption(aCx, opts, "characterData");
    docObs->mSubtree = GetBoolOption(aCx, opts, "subtree");
    if (docObs->mAttrOldValue) {
      docObs->mAttributes = PR_TRUE;
    }

    jsval afVal = JSVAL_VOID;
    if (JS_GetProperty(aCx, opts, "attributeFilter", &afVal) &&
        JSVAL_IS_OBJECT(afVal) && !JSVAL_IS_NULL(afVal)) {
      JSObject* afObj = JSVAL_TO_OBJECT(afVal);
      jsuint len = 0;
      if (JS_GetArrayLength(aCx, afObj, &len)) {
        jsuint i;
        for (i = 0; i < len; i++) {
          jsval elem = JSVAL_VOID;
          if (JS_GetElement(aCx, afObj, (jsint)i, &elem)) {
            JSString* s = JS_ValueToString(aCx, elem);
            if (s) {
              const PRUnichar* ch =
                NS_REINTERPRET_CAST(const PRUnichar*, JS_GetStringChars(s));
              size_t slen = JS_GetStringLength(s);
              if (ch) {
                nsString* str = new nsString(ch, (PRUint32)slen);
                if (str) docObs->mAttrFilter.AppendElement(str);
              }
            }
          }
        }
      }
    }
  }

  if (docObs->mAttrOldValue) {
    docObs->SnapshotElement(target, docObs->mSubtree);
  }

  doc->AddObserver(docObs);
  mo->mObserved.AppendElement(docObs);
  *aRval = JSVAL_VOID;
  return JS_TRUE;
}

static JSBool
MO_Disconnect(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  RZMutationObserver* mo =
    (RZMutationObserver*)JS_GetInstancePrivate(aCx, aObj, &sMutationObserverClass, nsnull);
  if (!mo) return JS_FALSE;
  mo->mDisconnected = PR_TRUE;
  mo->DisconnectAll();
  mo->ClearRecords();
  *aRval = JSVAL_VOID;
  return JS_TRUE;
}

static JSBool
MO_TakeRecords(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  RZMutationObserver* mo =
    (RZMutationObserver*)JS_GetInstancePrivate(aCx, aObj, &sMutationObserverClass, nsnull);
  if (!mo) return JS_FALSE;
  JSObject* arr = BuildRecordsArray(aCx, mo);
  if (!arr) return JS_FALSE;
  *aRval = OBJECT_TO_JSVAL(arr);
  return JS_TRUE;
}

static JSFunctionSpec sMOFuncs[] = {
  { "observe",     MO_Observe,     2, 0, 0 },
  { "disconnect",  MO_Disconnect,  0, 0, 0 },
  { "takeRecords", MO_TakeRecords, 0, 0, 0 },
  { nsnull, nsnull, 0, 0, 0 }
};

PRBool
RZInstallMutationObserverShim(nsGlobalWindow* aWin, JSObject* aGlobal)
{
  JSContext* cx = nsnull;
  nsCOMPtr<nsIJSContextStack> stack =
    do_GetService("@mozilla.org/js/xpc/ContextStack;1");
  if (stack) {
    stack->Peek(&cx);
  }
  if (!cx || !aGlobal) {
    return PR_FALSE;
  }

  jsval existing = JSVAL_VOID;
  if (JS_GetProperty(cx, aGlobal, "MutationObserver", &existing) &&
      JSVAL_IS_OBJECT(existing) && !JSVAL_IS_NULL(existing)) {
    return PR_TRUE;
  }

  if (!JS_InitClass(cx, aGlobal, nsnull, &sMutationObserverClass,
                    MO_Ctor, 1, nsnull, sMOFuncs, nsnull, nsnull)) {
    return PR_FALSE;
  }
  return PR_TRUE;
}
