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

#include "nsDOMURL.h"
#include "nsGlobalWindow.h"
#include "nsIScriptContext.h"
#include "nsCOMPtr.h"
#include "nsComponentManagerUtils.h"
#include "nsServiceManagerUtils.h"
#include "nsString.h"
#include "nsVoidArray.h"
#include "nsIStandardURL.h"
#include "nsIURL.h"
#include "nsIURI.h"
#include "nsIIOService.h"
#include "nsNetCID.h"
#include "nsJSUtils.h"
#include "nsIScriptGlobalObject.h"
#include "nsIScriptObjectPrincipal.h"
#include "nsIPrincipal.h"
#include "nsBlobRegistry.h"
#include "prprf.h"
#include "jsapi.h"
#include "jstypedarray.h"
#include <stdlib.h>

/* RetroZilla (card 202): native C++98 URL and URLSearchParams backed by
   Necko nsIStandardURL (@mozilla.org/network/standard-url;1).
   Strict VC6-safe C++98. */

static JSBool
ThrowTypeError(JSContext* aCx, const char* aMsg)
{
  JSObject* global = JS_GetGlobalObject(aCx);
  jsval ctorVal = JSVAL_VOID;
  if (global &&
      JS_GetProperty(aCx, global, "TypeError", &ctorVal) &&
      JSVAL_IS_OBJECT(ctorVal) && !JSVAL_IS_NULL(ctorVal)) {
    JSString* msgStr = JS_NewStringCopyZ(aCx, aMsg);
    if (msgStr) {
      jsval msgVal = STRING_TO_JSVAL(msgStr);
      jsval errVal = JSVAL_VOID;
      if (JS_CallFunctionValue(aCx, nsnull, ctorVal, 1, &msgVal, &errVal)) {
        JS_SetPendingException(aCx, errVal);
        return JS_FALSE;
      }
    }
  }
  JS_ReportError(aCx, "TypeError: %s", aMsg);
  return JS_FALSE;
}

static PRBool
JSValToUTF8(JSContext* aCx, jsval aVal, nsCAutoString& aOut)
{
  JSString* str = JS_ValueToString(aCx, aVal);
  if (!str) {
    return PR_FALSE;
  }
  const PRUnichar* chars =
    NS_REINTERPRET_CAST(const PRUnichar*, JS_GetStringChars(str));
  size_t len = JS_GetStringLength(str);
  if (!chars || len == 0) {
    aOut.Truncate();
    return PR_TRUE;
  }
  CopyUTF16toUTF8(nsDependentString(chars, len), aOut);
  return PR_TRUE;
}

static JSString*
UTF8ToJSString(JSContext* aCx, const nsACString& aStr)
{
  NS_ConvertUTF8toUTF16 u16(aStr);
  return JS_NewUCStringCopyN(aCx,
                             NS_REINTERPRET_CAST(const jschar*, u16.get()),
                             u16.Length());
}

static PRInt32
HexVal(char aCh)
{
  if (aCh >= '0' && aCh <= '9') return aCh - '0';
  if (aCh >= 'A' && aCh <= 'F') return aCh - 'A' + 10;
  if (aCh >= 'a' && aCh <= 'f') return aCh - 'a' + 10;
  return -1;
}

static void
DecodeFormComponent(const nsACString& aIn, nsCString& aOut)
{
  aOut.Truncate();
  const char* p = aIn.BeginReading();
  const char* end = aIn.EndReading();
  while (p < end) {
    char c = *p;
    if (c == '+') {
      aOut.Append(' ');
      p++;
    } else if (c == '%' && (p + 2) < end) {
      PRInt32 hi = HexVal(p[1]);
      PRInt32 lo = HexVal(p[2]);
      if (hi >= 0 && lo >= 0) {
        aOut.Append((char)((hi << 4) | lo));
        p += 3;
      } else {
        aOut.Append(c);
        p++;
      }
    } else {
      aOut.Append(c);
      p++;
    }
  }
}

static void
EncodeFormComponent(const nsACString& aIn, nsCString& aOut)
{
  static const char kHex[] = "0123456789ABCDEF";
  aOut.Truncate();
  const unsigned char* p = (const unsigned char*)aIn.BeginReading();
  const unsigned char* end = (const unsigned char*)aIn.EndReading();
  while (p < end) {
    unsigned char c = *p;
    if ((c >= 'A' && c <= 'Z') ||
        (c >= 'a' && c <= 'z') ||
        (c >= '0' && c <= '9') ||
        c == '*' || c == '-' || c == '.' || c == '_') {
      aOut.Append((char)c);
    } else if (c == ' ') {
      aOut.Append('+');
    } else {
      aOut.Append('%');
      aOut.Append(kHex[(c >> 4) & 0xF]);
      aOut.Append(kHex[c & 0xF]);
    }
    p++;
  }
}

/* ===================================================================== *
 * URLSearchParams & URLSearchParamsIterator                           *
 * ===================================================================== */

struct RZSearchParamPair {
  nsCString name;
  nsCString value;
};

struct RZURLSearchParamsData {
  nsVoidArray pairs;
  ~RZURLSearchParamsData() {
    Clear();
  }
  void Clear() {
    PRInt32 i;
    for (i = 0; i < pairs.Count(); i++) {
      delete (RZSearchParamPair*)pairs.ElementAt(i);
    }
    pairs.Clear();
  }
  void AppendPair(const nsACString& aName, const nsACString& aValue) {
    RZSearchParamPair* p = new RZSearchParamPair();
    if (p) {
      p->name = aName;
      p->value = aValue;
      pairs.AppendElement(p);
    }
  }
  void ParseQuery(const nsACString& aQuery) {
    Clear();
    const char* start = aQuery.BeginReading();
    const char* end = aQuery.EndReading();
    if (start < end && *start == '?') {
      start++;
    }
    while (start < end) {
      const char* amp = start;
      while (amp < end && *amp != '&') {
        amp++;
      }
      if (amp > start) {
        const char* eq = start;
        while (eq < amp && *eq != '=') {
          eq++;
        }
        nsCAutoString k, v;
        if (eq < amp) {
          DecodeFormComponent(Substring(start, eq), k);
          DecodeFormComponent(Substring(eq + 1, amp), v);
        } else {
          DecodeFormComponent(Substring(start, amp), k);
        }
        AppendPair(k, v);
      }
      start = (amp < end) ? (amp + 1) : end;
    }
  }
  void Serialize(nsCString& aOut) {
    aOut.Truncate();
    PRInt32 i;
    for (i = 0; i < pairs.Count(); i++) {
      RZSearchParamPair* p = (RZSearchParamPair*)pairs.ElementAt(i);
      if (i > 0) {
        aOut.Append('&');
      }
      nsCAutoString ek, ev;
      EncodeFormComponent(p->name, ek);
      EncodeFormComponent(p->value, ev);
      aOut.Append(ek);
      aOut.Append('=');
      aOut.Append(ev);
    }
  }
};

struct RZURLData {
  nsCOMPtr<nsIURI> uri;
};

static void URL_Finalize(JSContext* aCx, JSObject* aObj);
static void USP_Finalize(JSContext* aCx, JSObject* aObj);
static void USPIter_Finalize(JSContext* aCx, JSObject* aObj);

static JSClass sURLClass = {
  "URL",
  JSCLASS_HAS_PRIVATE | JSCLASS_HAS_RESERVED_SLOTS(1),
  JS_PropertyStub, JS_PropertyStub, JS_PropertyStub, JS_PropertyStub,
  JS_EnumerateStub, JS_ResolveStub, JS_ConvertStub, URL_Finalize,
  JSCLASS_NO_OPTIONAL_MEMBERS
};

static JSClass sUSPClass = {
  "URLSearchParams",
  JSCLASS_HAS_PRIVATE | JSCLASS_HAS_RESERVED_SLOTS(1),
  JS_PropertyStub, JS_PropertyStub, JS_PropertyStub, JS_PropertyStub,
  JS_EnumerateStub, JS_ResolveStub, JS_ConvertStub, USP_Finalize,
  JSCLASS_NO_OPTIONAL_MEMBERS
};

static JSClass sUSPIterClass = {
  "URLSearchParamsIterator",
  JSCLASS_HAS_PRIVATE | JSCLASS_HAS_RESERVED_SLOTS(1),
  JS_PropertyStub, JS_PropertyStub, JS_PropertyStub, JS_PropertyStub,
  JS_EnumerateStub, JS_ResolveStub, JS_ConvertStub, USPIter_Finalize,
  JSCLASS_NO_OPTIONAL_MEMBERS
};

static void
SyncURLFromSearchParams(JSContext* aCx, JSObject* aUspObj,
                        RZURLSearchParamsData* aData)
{
  jsval ownerVal = JSVAL_VOID;
  if (!JS_GetReservedSlot(aCx, aUspObj, 0, &ownerVal) ||
      !JSVAL_IS_OBJECT(ownerVal) || JSVAL_IS_NULL(ownerVal)) {
    return;
  }
  JSObject* urlObj = JSVAL_TO_OBJECT(ownerVal);
  RZURLData* urlData = (RZURLData*)JS_GetInstancePrivate(aCx, urlObj, &sURLClass, nsnull);
  if (!urlData || !urlData->uri) {
    return;
  }
  nsCOMPtr<nsIURL> url(do_QueryInterface(urlData->uri));
  if (url) {
    nsCAutoString q;
    aData->Serialize(q);
    url->SetQuery(q);
  }
}

static void
USP_Finalize(JSContext* aCx, JSObject* aObj)
{
  RZURLSearchParamsData* data = (RZURLSearchParamsData*)JS_GetPrivate(aCx, aObj);
  if (data) {
    delete data;
  }
}

static JSBool
USP_Ctor(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  if (!JS_IsConstructing(aCx)) {
    return ThrowTypeError(aCx, "URLSearchParams constructor requires new");
  }
  RZURLSearchParamsData* data = new RZURLSearchParamsData();
  if (!data) {
    JS_ReportOutOfMemory(aCx);
    return JS_FALSE;
  }
  JS_SetPrivate(aCx, aObj, data);
  JS_SetReservedSlot(aCx, aObj, 0, JSVAL_NULL);

  if (aArgc > 0 && !JSVAL_IS_VOID(aArgv[0]) && !JSVAL_IS_NULL(aArgv[0])) {
    jsval init = aArgv[0];
    if (JSVAL_IS_STRING(init)) {
      nsCAutoString q;
      if (!JSValToUTF8(aCx, init, q)) {
        return JS_FALSE;
      }
      data->ParseQuery(q);
    } else if (JSVAL_IS_OBJECT(init)) {
      JSObject* initObj = JSVAL_TO_OBJECT(init);
      RZURLSearchParamsData* other =
        (RZURLSearchParamsData*)JS_GetInstancePrivate(aCx, initObj, &sUSPClass, nsnull);
      if (other) {
        PRInt32 i;
        for (i = 0; i < other->pairs.Count(); i++) {
          RZSearchParamPair* p = (RZSearchParamPair*)other->pairs.ElementAt(i);
          data->AppendPair(p->name, p->value);
        }
      } else {
        jsval lenVal = JSVAL_VOID;
        jsuint len = 0;
        if (JS_IsArrayObject(aCx, initObj) ||
            (JS_GetProperty(aCx, initObj, "length", &lenVal) &&
             JSVAL_IS_NUMBER(lenVal))) {
          if (!JS_GetArrayLength(aCx, initObj, &len)) {
            jsdouble d = 0;
            if (JS_ValueToNumber(aCx, lenVal, &d) && d >= 0) {
              len = (jsuint)d;
            }
          }
          jsuint i;
          for (i = 0; i < len; i++) {
            jsval elem = JSVAL_VOID;
            if (!JS_GetElement(aCx, initObj, (jsint)i, &elem) ||
                !JSVAL_IS_OBJECT(elem) || JSVAL_IS_NULL(elem)) {
              continue;
            }
            JSObject* pairObj = JSVAL_TO_OBJECT(elem);
            jsval kVal = JSVAL_VOID, vVal = JSVAL_VOID;
            if (!JS_GetElement(aCx, pairObj, 0, &kVal) ||
                !JS_GetElement(aCx, pairObj, 1, &vVal)) {
              return JS_FALSE;
            }
            nsCAutoString k, v;
            if (!JSValToUTF8(aCx, kVal, k) || !JSValToUTF8(aCx, vVal, v)) {
              return JS_FALSE;
            }
            data->AppendPair(k, v);
          }
        } else {
          JSIdArray* ids = JS_Enumerate(aCx, initObj);
          if (ids) {
            jsint i;
            for (i = 0; i < ids->length; i++) {
              jsval keyVal = JSVAL_VOID, propVal = JSVAL_VOID;
              if (!JS_IdToValue(aCx, ids->vector[i], &keyVal)) {
                continue;
              }
              nsCAutoString k, v;
              if (!JSValToUTF8(aCx, keyVal, k)) {
                JS_DestroyIdArray(aCx, ids);
                return JS_FALSE;
              }
              if (!JS_GetProperty(aCx, initObj, k.get(), &propVal)) {
                JS_DestroyIdArray(aCx, ids);
                return JS_FALSE;
              }
              if (!JSValToUTF8(aCx, propVal, v)) {
                JS_DestroyIdArray(aCx, ids);
                return JS_FALSE;
              }
              data->AppendPair(k, v);
            }
            JS_DestroyIdArray(aCx, ids);
          }
        }
      }
    } else {
      nsCAutoString q;
      if (!JSValToUTF8(aCx, init, q)) {
        return JS_FALSE;
      }
      data->ParseQuery(q);
    }
  }

  *aRval = OBJECT_TO_JSVAL(aObj);
  return JS_TRUE;
}

static RZURLSearchParamsData*
GetUSPData(JSContext* aCx, JSObject* aObj)
{
  RZURLSearchParamsData* data =
    (RZURLSearchParamsData*)JS_GetInstancePrivate(aCx, aObj, &sUSPClass, nsnull);
  if (!data) {
    ThrowTypeError(aCx, "illegal invocation on URLSearchParams");
  }
  return data;
}

static JSBool
USP_Get(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  RZURLSearchParamsData* data = GetUSPData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString name;
  if (!JSValToUTF8(aCx, aArgc > 0 ? aArgv[0] : JSVAL_VOID, name)) {
    return JS_FALSE;
  }
  PRInt32 i;
  for (i = 0; i < data->pairs.Count(); i++) {
    RZSearchParamPair* p = (RZSearchParamPair*)data->pairs.ElementAt(i);
    if (p->name.Equals(name)) {
      JSString* s = UTF8ToJSString(aCx, p->value);
      if (!s) return JS_FALSE;
      *aRval = STRING_TO_JSVAL(s);
      return JS_TRUE;
    }
  }
  *aRval = JSVAL_NULL;
  return JS_TRUE;
}

static JSBool
USP_GetAll(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  RZURLSearchParamsData* data = GetUSPData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString name;
  if (!JSValToUTF8(aCx, aArgc > 0 ? aArgv[0] : JSVAL_VOID, name)) {
    return JS_FALSE;
  }
  if (!JS_EnterLocalRootScope(aCx))
    return JS_FALSE;
  JSObject* arr = JS_NewArrayObject(aCx, 0, nsnull);
  if (!arr) {
    JS_LeaveLocalRootScope(aCx);
    return JS_FALSE;
  }
  jsuint outIdx = 0;
  PRInt32 i;
  for (i = 0; i < data->pairs.Count(); i++) {
    RZSearchParamPair* p = (RZSearchParamPair*)data->pairs.ElementAt(i);
    if (p->name.Equals(name)) {
      JSString* s = UTF8ToJSString(aCx, p->value);
      if (!s) {
        JS_LeaveLocalRootScope(aCx);
        return JS_FALSE;
      }
      jsval sv = STRING_TO_JSVAL(s);
      if (!JS_SetElement(aCx, arr, (jsint)outIdx++, &sv)) {
        JS_LeaveLocalRootScope(aCx);
        return JS_FALSE;
      }
    }
  }
  *aRval = OBJECT_TO_JSVAL(arr);
  JS_LeaveLocalRootScopeWithResult(aCx, *aRval);
  return JS_TRUE;
}

static JSBool
USP_Has(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  RZURLSearchParamsData* data = GetUSPData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString name, value;
  if (!JSValToUTF8(aCx, aArgc > 0 ? aArgv[0] : JSVAL_VOID, name)) {
    return JS_FALSE;
  }
  PRBool hasValue = (aArgc >= 2 && !JSVAL_IS_VOID(aArgv[1]));
  if (hasValue && !JSValToUTF8(aCx, aArgv[1], value)) {
    return JS_FALSE;
  }
  PRInt32 i;
  for (i = 0; i < data->pairs.Count(); i++) {
    RZSearchParamPair* p = (RZSearchParamPair*)data->pairs.ElementAt(i);
    if (p->name.Equals(name) && (!hasValue || p->value.Equals(value))) {
      *aRval = JSVAL_TRUE;
      return JS_TRUE;
    }
  }
  *aRval = JSVAL_FALSE;
  return JS_TRUE;
}

static JSBool
USP_Set(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  RZURLSearchParamsData* data = GetUSPData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString name, value;
  if (!JSValToUTF8(aCx, aArgc > 0 ? aArgv[0] : JSVAL_VOID, name) ||
      !JSValToUTF8(aCx, aArgc > 1 ? aArgv[1] : JSVAL_VOID, value)) {
    return JS_FALSE;
  }
  PRBool found = PR_FALSE;
  PRInt32 i;
  for (i = 0; i < data->pairs.Count(); i++) {
    RZSearchParamPair* p = (RZSearchParamPair*)data->pairs.ElementAt(i);
    if (p->name.Equals(name)) {
      if (!found) {
        p->value = value;
        found = PR_TRUE;
      } else {
        data->pairs.RemoveElementAt(i);
        delete p;
        i--;
      }
    }
  }
  if (!found) {
    data->AppendPair(name, value);
  }
  SyncURLFromSearchParams(aCx, aObj, data);
  *aRval = JSVAL_VOID;
  return JS_TRUE;
}

static JSBool
USP_Append(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  RZURLSearchParamsData* data = GetUSPData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString name, value;
  if (!JSValToUTF8(aCx, aArgc > 0 ? aArgv[0] : JSVAL_VOID, name) ||
      !JSValToUTF8(aCx, aArgc > 1 ? aArgv[1] : JSVAL_VOID, value)) {
    return JS_FALSE;
  }
  data->AppendPair(name, value);
  SyncURLFromSearchParams(aCx, aObj, data);
  *aRval = JSVAL_VOID;
  return JS_TRUE;
}

static JSBool
USP_Delete(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  RZURLSearchParamsData* data = GetUSPData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString name, value;
  if (!JSValToUTF8(aCx, aArgc > 0 ? aArgv[0] : JSVAL_VOID, name)) {
    return JS_FALSE;
  }
  PRBool hasValue = (aArgc >= 2 && !JSVAL_IS_VOID(aArgv[1]));
  if (hasValue && !JSValToUTF8(aCx, aArgv[1], value)) {
    return JS_FALSE;
  }
  PRInt32 i;
  for (i = data->pairs.Count() - 1; i >= 0; i--) {
    RZSearchParamPair* p = (RZSearchParamPair*)data->pairs.ElementAt(i);
    if (p->name.Equals(name) && (!hasValue || p->value.Equals(value))) {
      data->pairs.RemoveElementAt(i);
      delete p;
    }
  }
  SyncURLFromSearchParams(aCx, aObj, data);
  *aRval = JSVAL_VOID;
  return JS_TRUE;
}

static JSBool
USP_Sort(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  RZURLSearchParamsData* data = GetUSPData(aCx, aObj);
  if (!data) return JS_FALSE;
  PRInt32 n = data->pairs.Count();
  PRInt32 i, j;
  for (i = 1; i < n; i++) {
    RZSearchParamPair* cur = (RZSearchParamPair*)data->pairs.ElementAt(i);
    j = i - 1;
    while (j >= 0) {
      RZSearchParamPair* prev = (RZSearchParamPair*)data->pairs.ElementAt(j);
      if (strcmp(prev->name.get(), cur->name.get()) <= 0) {
        break;
      }
      data->pairs.ReplaceElementAt(prev, j + 1);
      j--;
    }
    data->pairs.ReplaceElementAt(cur, j + 1);
  }
  SyncURLFromSearchParams(aCx, aObj, data);
  *aRval = JSVAL_VOID;
  return JS_TRUE;
}

static JSBool
USP_ToString(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  RZURLSearchParamsData* data = GetUSPData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString s;
  data->Serialize(s);
  JSString* str = UTF8ToJSString(aCx, s);
  if (!str) return JS_FALSE;
  *aRval = STRING_TO_JSVAL(str);
  return JS_TRUE;
}

static JSBool
USP_ForEach(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  RZURLSearchParamsData* data = GetUSPData(aCx, aObj);
  if (!data) return JS_FALSE;
  if (aArgc < 1 || !JS_ObjectIsFunction(aCx, JSVAL_IS_OBJECT(aArgv[0]) ? JSVAL_TO_OBJECT(aArgv[0]) : nsnull)) {
    return ThrowTypeError(aCx, "URLSearchParams.forEach callback must be a function");
  }
  JSObject* thisObj = (aArgc > 1 && JSVAL_IS_OBJECT(aArgv[1]) && !JSVAL_IS_NULL(aArgv[1]))
                    ? JSVAL_TO_OBJECT(aArgv[1]) : JS_GetGlobalObject(aCx);
  PRInt32 i;
  for (i = 0; i < data->pairs.Count(); i++) {
    RZSearchParamPair* p = (RZSearchParamPair*)data->pairs.ElementAt(i);
    JSString* vStr = UTF8ToJSString(aCx, p->value);
    JSString* kStr = UTF8ToJSString(aCx, p->name);
    if (!vStr || !kStr) return JS_FALSE;
    jsval args[3];
    args[0] = STRING_TO_JSVAL(vStr);
    args[1] = STRING_TO_JSVAL(kStr);
    args[2] = OBJECT_TO_JSVAL(aObj);
    jsval rval = JSVAL_VOID;
    if (!JS_CallFunctionValue(aCx, thisObj, aArgv[0], 3, args, &rval)) {
      return JS_FALSE;
    }
  }
  *aRval = JSVAL_VOID;
  return JS_TRUE;
}

/* ---- URLSearchParamsIterator ---- */

struct RZUSPIterData {
  PRInt32 index;
  PRUint8 kind; /* 0=entries, 1=keys, 2=values */
};

static void
USPIter_Finalize(JSContext* aCx, JSObject* aObj)
{
  RZUSPIterData* it = (RZUSPIterData*)JS_GetPrivate(aCx, aObj);
  if (it) {
    delete it;
  }
}

static JSBool
USPIter_Self(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  *aRval = OBJECT_TO_JSVAL(aObj);
  return JS_TRUE;
}

static JSBool
USPIter_Next(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  RZUSPIterData* it = (RZUSPIterData*)JS_GetInstancePrivate(aCx, aObj, &sUSPIterClass, nsnull);
  if (!it) {
    JS_ReportError(aCx, "TypeError: illegal invocation on URLSearchParamsIterator");
    return JS_FALSE;
  }
  jsval uspVal = JSVAL_VOID;
  RZURLSearchParamsData* data = nsnull;
  if (JS_GetReservedSlot(aCx, aObj, 0, &uspVal) &&
      JSVAL_IS_OBJECT(uspVal) && !JSVAL_IS_NULL(uspVal)) {
    data = (RZURLSearchParamsData*)JS_GetInstancePrivate(
      aCx, JSVAL_TO_OBJECT(uspVal), &sUSPClass, nsnull);
  }
  if (!JS_EnterLocalRootScope(aCx))
    return JS_FALSE;
  JSObject* res = JS_NewObject(aCx, nsnull, nsnull, nsnull);
  if (!res) {
    JS_LeaveLocalRootScope(aCx);
    return JS_FALSE;
  }

  jsval val = JSVAL_VOID;
  JSBool done = JS_TRUE;
  if (data && it->index < data->pairs.Count()) {
    RZSearchParamPair* p = (RZSearchParamPair*)data->pairs.ElementAt(it->index++);
    done = JS_FALSE;
    if (it->kind == 1) {
      JSString* ks = UTF8ToJSString(aCx, p->name);
      if (!ks) { JS_LeaveLocalRootScope(aCx); return JS_FALSE; }
      val = STRING_TO_JSVAL(ks);
    } else if (it->kind == 2) {
      JSString* vs = UTF8ToJSString(aCx, p->value);
      if (!vs) { JS_LeaveLocalRootScope(aCx); return JS_FALSE; }
      val = STRING_TO_JSVAL(vs);
    } else {
      JSString* ks = UTF8ToJSString(aCx, p->name);
      JSString* vs = UTF8ToJSString(aCx, p->value);
      if (!ks || !vs) { JS_LeaveLocalRootScope(aCx); return JS_FALSE; }
      jsval pairVals[2];
      pairVals[0] = STRING_TO_JSVAL(ks);
      pairVals[1] = STRING_TO_JSVAL(vs);
      JSObject* pairArr = JS_NewArrayObject(aCx, 2, pairVals);
      if (!pairArr) { JS_LeaveLocalRootScope(aCx); return JS_FALSE; }
      val = OBJECT_TO_JSVAL(pairArr);
    }
  }
  jsval doneVal = done ? JSVAL_TRUE : JSVAL_FALSE;
  if (!JS_SetProperty(aCx, res, "value", &val) ||
      !JS_SetProperty(aCx, res, "done", &doneVal)) {
    JS_LeaveLocalRootScope(aCx);
    return JS_FALSE;
  }
  *aRval = OBJECT_TO_JSVAL(res);
  JS_LeaveLocalRootScopeWithResult(aCx, *aRval);
  return JS_TRUE;
}

static JSFunctionSpec sUSPIterFuncs[] = {
  { "next",       USPIter_Next, 0, 0, 0 },
  { "@@iterator", USPIter_Self, 0, 0, 0 },
  { nsnull, nsnull, 0, 0, 0 }
};

static JSBool
USP_MakeIter(JSContext* aCx, JSObject* aObj, PRUint8 aKind, jsval* aRval)
{
  if (!GetUSPData(aCx, aObj)) return JS_FALSE;
  JSObject* iterObj = JS_NewObject(aCx, &sUSPIterClass, nsnull, nsnull);
  if (!iterObj) return JS_FALSE;
  RZUSPIterData* it = new RZUSPIterData();
  if (!it) {
    JS_ReportOutOfMemory(aCx);
    return JS_FALSE;
  }
  it->index = 0;
  it->kind = aKind;
  JS_SetPrivate(aCx, iterObj, it);
  JS_SetReservedSlot(aCx, iterObj, 0, OBJECT_TO_JSVAL(aObj));
  if (!JS_DefineFunctions(aCx, iterObj, sUSPIterFuncs)) {
    return JS_FALSE;
  }
  *aRval = OBJECT_TO_JSVAL(iterObj);
  return JS_TRUE;
}

static JSBool
USP_Entries(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  return USP_MakeIter(aCx, aObj, 0, aRval);
}

static JSBool
USP_Keys(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  return USP_MakeIter(aCx, aObj, 1, aRval);
}

static JSBool
USP_Values(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  return USP_MakeIter(aCx, aObj, 2, aRval);
}

static JSBool
USP_GetSize(JSContext* aCx, JSObject* aObj, jsval aId, jsval* aVp)
{
  RZURLSearchParamsData* data = GetUSPData(aCx, aObj);
  if (!data) return JS_FALSE;
  return JS_NewNumberValue(aCx, (jsdouble)data->pairs.Count(), aVp);
}

static JSPropertySpec sUSPProps[] = {
  { "size", 0, JSPROP_ENUMERATE | JSPROP_SHARED | JSPROP_READONLY, USP_GetSize, nsnull },
  { nsnull, 0, 0, nsnull, nsnull }
};

static JSFunctionSpec sUSPFuncs[] = {
  { "get",        USP_Get,      1, 0, 0 },
  { "getAll",     USP_GetAll,   1, 0, 0 },
  { "has",        USP_Has,      1, 0, 0 },
  { "set",        USP_Set,      2, 0, 0 },
  { "append",     USP_Append,   2, 0, 0 },
  { "delete",     USP_Delete,   1, 0, 0 },
  { "sort",       USP_Sort,     0, 0, 0 },
  { "toString",   USP_ToString, 0, 0, 0 },
  { "entries",    USP_Entries,  0, 0, 0 },
  { "keys",       USP_Keys,     0, 0, 0 },
  { "values",     USP_Values,   0, 0, 0 },
  { "forEach",    USP_ForEach,  1, 0, 0 },
  { "@@iterator", USP_Entries,  0, 0, 0 },
  { nsnull, nsnull, 0, 0, 0 }
};

/* ===================================================================== *
 * URL (backed by Necko nsIStandardURL)                                  *
 * ===================================================================== */

static PRInt32
DefaultPortForScheme(const nsACString& aScheme)
{
  if (aScheme.EqualsLiteral("http") || aScheme.EqualsLiteral("ws")) {
    return 80;
  }
  if (aScheme.EqualsLiteral("https") || aScheme.EqualsLiteral("wss")) {
    return 443;
  }
  if (aScheme.EqualsLiteral("ftp")) {
    return 21;
  }
  return -1;
}

static nsresult
ParseNeckoURL(const nsACString& aSpec, nsIURI* aBase, nsIURI** aOut)
{
  *aOut = nsnull;
  nsresult rv;
  nsCOMPtr<nsIIOService> ios = do_GetService("@mozilla.org/network/io-service;1");
  if (ios) {
    rv = ios->NewURI(aSpec, "UTF-8", aBase, aOut);
    if (NS_SUCCEEDED(rv) && *aOut) {
      nsCOMPtr<nsIURL> asURL = do_QueryInterface(*aOut);
      if (asURL) {
        return NS_OK;
      }
      nsCAutoString scheme;
      (*aOut)->GetScheme(scheme);
      PRInt32 defPort = DefaultPortForScheme(scheme);
      if (defPort > 0 || nsCAutoString(aSpec).Find("://") >= 0) {
        nsCOMPtr<nsIStandardURL> stdURL =
          do_CreateInstance("@mozilla.org/network/standard-url;1", &rv);
        if (NS_SUCCEEDED(rv) && stdURL) {
          rv = stdURL->Init(nsIStandardURL::URLTYPE_STANDARD, defPort,
                            aSpec, "UTF-8", aBase);
          if (NS_SUCCEEDED(rv)) {
            NS_RELEASE(*aOut);
            return CallQueryInterface(stdURL, aOut);
          }
        }
      }
      return NS_OK;
    }
  }
  return NS_ERROR_MALFORMED_URI;
}

static void
URL_Finalize(JSContext* aCx, JSObject* aObj)
{
  RZURLData* data = (RZURLData*)JS_GetPrivate(aCx, aObj);
  if (data) {
    delete data;
  }
}

static JSBool
URL_Ctor(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  if (!JS_IsConstructing(aCx)) {
    return ThrowTypeError(aCx, "URL constructor requires new");
  }
  if (aArgc < 1) {
    return ThrowTypeError(aCx, "URL requires at least 1 argument");
  }
  nsCAutoString urlStr;
  if (!JSValToUTF8(aCx, aArgv[0], urlStr)) {
    return JS_FALSE;
  }
  nsCOMPtr<nsIURI> baseURI;
  if (aArgc >= 2 && !JSVAL_IS_VOID(aArgv[1]) && !JSVAL_IS_NULL(aArgv[1])) {
    nsCAutoString baseStr;
    if (!JSValToUTF8(aCx, aArgv[1], baseStr)) {
      return JS_FALSE;
    }
    if (NS_FAILED(ParseNeckoURL(baseStr, nsnull, getter_AddRefs(baseURI)))) {
      return ThrowTypeError(aCx, "Invalid base URL");
    }
  }

  nsCOMPtr<nsIURI> uri;
  if (NS_FAILED(ParseNeckoURL(urlStr, baseURI, getter_AddRefs(uri))) || !uri) {
    return ThrowTypeError(aCx, "Invalid URL");
  }

  RZURLData* data = new RZURLData();
  if (!data) {
    JS_ReportOutOfMemory(aCx);
    return JS_FALSE;
  }
  data->uri = uri;
  JS_SetPrivate(aCx, aObj, data);
  JS_SetReservedSlot(aCx, aObj, 0, JSVAL_NULL);
  *aRval = OBJECT_TO_JSVAL(aObj);
  return JS_TRUE;
}

static RZURLData*
GetURLData(JSContext* aCx, JSObject* aObj)
{
  RZURLData* data =
    (RZURLData*)JS_GetInstancePrivate(aCx, aObj, &sURLClass, nsnull);
  if (!data || !data->uri) {
    ThrowTypeError(aCx, "illegal invocation on URL");
    return nsnull;
  }
  return data;
}

static void
SyncSearchParamsFromURL(JSContext* aCx, JSObject* aUrlObj, nsIURI* aURI)
{
  jsval spVal = JSVAL_VOID;
  if (!JS_GetReservedSlot(aCx, aUrlObj, 0, &spVal) ||
      !JSVAL_IS_OBJECT(spVal) || JSVAL_IS_NULL(spVal)) {
    return;
  }
  RZURLSearchParamsData* spData =
    (RZURLSearchParamsData*)JS_GetInstancePrivate(aCx, JSVAL_TO_OBJECT(spVal), &sUSPClass, nsnull);
  if (!spData) {
    return;
  }
  nsCOMPtr<nsIURL> url(do_QueryInterface(aURI));
  nsCAutoString q;
  if (url) {
    url->GetQuery(q);
  }
  spData->ParseQuery(q);
}

static JSBool
URL_GetHref(JSContext* aCx, JSObject* aObj, jsval aId, jsval* aVp)
{
  RZURLData* data = GetURLData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString spec;
  data->uri->GetSpec(spec);
  JSString* s = UTF8ToJSString(aCx, spec);
  if (!s) return JS_FALSE;
  *aVp = STRING_TO_JSVAL(s);
  return JS_TRUE;
}

static JSBool
URL_SetHref(JSContext* aCx, JSObject* aObj, jsval aId, jsval* aVp)
{
  RZURLData* data = GetURLData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString spec;
  if (!JSValToUTF8(aCx, *aVp, spec)) return JS_FALSE;
  nsCOMPtr<nsIURI> newURI;
  if (NS_FAILED(ParseNeckoURL(spec, nsnull, getter_AddRefs(newURI))) || !newURI) {
    return ThrowTypeError(aCx, "Invalid URL");
  }
  data->uri = newURI;
  SyncSearchParamsFromURL(aCx, aObj, data->uri);
  return JS_TRUE;
}

static JSBool
URL_GetOrigin(JSContext* aCx, JSObject* aObj, jsval aId, jsval* aVp)
{
  RZURLData* data = GetURLData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString scheme, hostPort, origin;
  data->uri->GetScheme(scheme);
  data->uri->GetHostPort(hostPort);
  if (!hostPort.IsEmpty()) {
    origin = scheme + NS_LITERAL_CSTRING("://") + hostPort;
  } else {
    origin.AssignLiteral("null");
  }
  JSString* s = UTF8ToJSString(aCx, origin);
  if (!s) return JS_FALSE;
  *aVp = STRING_TO_JSVAL(s);
  return JS_TRUE;
}

static JSBool
URL_GetProtocol(JSContext* aCx, JSObject* aObj, jsval aId, jsval* aVp)
{
  RZURLData* data = GetURLData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString scheme;
  data->uri->GetScheme(scheme);
  scheme.Append(':');
  JSString* s = UTF8ToJSString(aCx, scheme);
  if (!s) return JS_FALSE;
  *aVp = STRING_TO_JSVAL(s);
  return JS_TRUE;
}

static JSBool
URL_SetProtocol(JSContext* aCx, JSObject* aObj, jsval aId, jsval* aVp)
{
  RZURLData* data = GetURLData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString scheme;
  if (!JSValToUTF8(aCx, *aVp, scheme)) return JS_FALSE;
  PRInt32 colon = scheme.FindChar(':');
  if (colon >= 0) {
    scheme.Truncate(colon);
  }
  data->uri->SetScheme(scheme);
  return JS_TRUE;
}

static JSBool
URL_GetUsername(JSContext* aCx, JSObject* aObj, jsval aId, jsval* aVp)
{
  RZURLData* data = GetURLData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString username;
  if (NS_FAILED(data->uri->GetUsername(username))) {
    username.Truncate();
  }
  JSString* s = UTF8ToJSString(aCx, username);
  if (!s) return JS_FALSE;
  *aVp = STRING_TO_JSVAL(s);
  return JS_TRUE;
}

static JSBool
URL_SetUsername(JSContext* aCx, JSObject* aObj, jsval aId, jsval* aVp)
{
  RZURLData* data = GetURLData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString username;
  if (!JSValToUTF8(aCx, *aVp, username)) return JS_FALSE;
  data->uri->SetUsername(username);
  return JS_TRUE;
}

static JSBool
URL_GetPassword(JSContext* aCx, JSObject* aObj, jsval aId, jsval* aVp)
{
  RZURLData* data = GetURLData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString password;
  if (NS_FAILED(data->uri->GetPassword(password))) {
    password.Truncate();
  }
  JSString* s = UTF8ToJSString(aCx, password);
  if (!s) return JS_FALSE;
  *aVp = STRING_TO_JSVAL(s);
  return JS_TRUE;
}

static JSBool
URL_SetPassword(JSContext* aCx, JSObject* aObj, jsval aId, jsval* aVp)
{
  RZURLData* data = GetURLData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString password;
  if (!JSValToUTF8(aCx, *aVp, password)) return JS_FALSE;
  data->uri->SetPassword(password);
  return JS_TRUE;
}

static JSBool
URL_GetHost(JSContext* aCx, JSObject* aObj, jsval aId, jsval* aVp)
{
  RZURLData* data = GetURLData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString hostPort;
  data->uri->GetHostPort(hostPort);
  JSString* s = UTF8ToJSString(aCx, hostPort);
  if (!s) return JS_FALSE;
  *aVp = STRING_TO_JSVAL(s);
  return JS_TRUE;
}

static JSBool
URL_SetHost(JSContext* aCx, JSObject* aObj, jsval aId, jsval* aVp)
{
  RZURLData* data = GetURLData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString hostPort;
  if (!JSValToUTF8(aCx, *aVp, hostPort)) return JS_FALSE;
  data->uri->SetHostPort(hostPort);
  return JS_TRUE;
}

static JSBool
URL_GetHostname(JSContext* aCx, JSObject* aObj, jsval aId, jsval* aVp)
{
  RZURLData* data = GetURLData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString host;
  data->uri->GetHost(host);
  JSString* s = UTF8ToJSString(aCx, host);
  if (!s) return JS_FALSE;
  *aVp = STRING_TO_JSVAL(s);
  return JS_TRUE;
}

static JSBool
URL_SetHostname(JSContext* aCx, JSObject* aObj, jsval aId, jsval* aVp)
{
  RZURLData* data = GetURLData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString host;
  if (!JSValToUTF8(aCx, *aVp, host)) return JS_FALSE;
  data->uri->SetHost(host);
  return JS_TRUE;
}

static JSBool
URL_GetPort(JSContext* aCx, JSObject* aObj, jsval aId, jsval* aVp)
{
  RZURLData* data = GetURLData(aCx, aObj);
  if (!data) return JS_FALSE;
  PRInt32 port = -1;
  data->uri->GetPort(&port);
  if (port >= 0) {
    nsCAutoString scheme;
    data->uri->GetScheme(scheme);
    if (port == DefaultPortForScheme(scheme)) {
      port = -1;
    }
  }
  nsCAutoString portStr;
  if (port >= 0) {
    char buf[32];
    PR_snprintf(buf, sizeof(buf), "%d", port);
    portStr.Assign(buf);
  }
  JSString* s = UTF8ToJSString(aCx, portStr);
  if (!s) return JS_FALSE;
  *aVp = STRING_TO_JSVAL(s);
  return JS_TRUE;
}

static JSBool
URL_SetPort(JSContext* aCx, JSObject* aObj, jsval aId, jsval* aVp)
{
  RZURLData* data = GetURLData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString portStr;
  if (!JSValToUTF8(aCx, *aVp, portStr)) return JS_FALSE;
  if (portStr.IsEmpty()) {
    data->uri->SetPort(-1);
  } else {
    data->uri->SetPort(atoi(portStr.get()));
  }
  return JS_TRUE;
}

static JSBool
URL_GetPathname(JSContext* aCx, JSObject* aObj, jsval aId, jsval* aVp)
{
  RZURLData* data = GetURLData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString path;
  nsCOMPtr<nsIURL> url(do_QueryInterface(data->uri));
  if (url) {
    url->GetFilePath(path);
  } else {
    data->uri->GetPath(path);
  }
  if (path.IsEmpty()) {
    path.AssignLiteral("/");
  }
  JSString* s = UTF8ToJSString(aCx, path);
  if (!s) return JS_FALSE;
  *aVp = STRING_TO_JSVAL(s);
  return JS_TRUE;
}

static JSBool
URL_SetPathname(JSContext* aCx, JSObject* aObj, jsval aId, jsval* aVp)
{
  RZURLData* data = GetURLData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString path;
  if (!JSValToUTF8(aCx, *aVp, path)) return JS_FALSE;
  nsCOMPtr<nsIURL> url(do_QueryInterface(data->uri));
  if (url) {
    url->SetFilePath(path);
  } else {
    data->uri->SetPath(path);
  }
  return JS_TRUE;
}

static JSBool
URL_GetSearch(JSContext* aCx, JSObject* aObj, jsval aId, jsval* aVp)
{
  RZURLData* data = GetURLData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString q;
  nsCOMPtr<nsIURL> url(do_QueryInterface(data->uri));
  if (url) {
    url->GetQuery(q);
  }
  if (!q.IsEmpty()) {
    q.Insert('?', 0);
  }
  JSString* s = UTF8ToJSString(aCx, q);
  if (!s) return JS_FALSE;
  *aVp = STRING_TO_JSVAL(s);
  return JS_TRUE;
}

static JSBool
URL_SetSearch(JSContext* aCx, JSObject* aObj, jsval aId, jsval* aVp)
{
  RZURLData* data = GetURLData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString q;
  if (!JSValToUTF8(aCx, *aVp, q)) return JS_FALSE;
  if (!q.IsEmpty() && q.CharAt(0) == '?') {
    q.Cut(0, 1);
  }
  nsCOMPtr<nsIURL> url(do_QueryInterface(data->uri));
  if (url) {
    url->SetQuery(q);
  }
  SyncSearchParamsFromURL(aCx, aObj, data->uri);
  return JS_TRUE;
}

static JSBool
URL_GetHash(JSContext* aCx, JSObject* aObj, jsval aId, jsval* aVp)
{
  RZURLData* data = GetURLData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString r;
  nsCOMPtr<nsIURL> url(do_QueryInterface(data->uri));
  if (url) {
    url->GetRef(r);
  }
  if (!r.IsEmpty()) {
    r.Insert('#', 0);
  }
  JSString* s = UTF8ToJSString(aCx, r);
  if (!s) return JS_FALSE;
  *aVp = STRING_TO_JSVAL(s);
  return JS_TRUE;
}

static JSBool
URL_SetHash(JSContext* aCx, JSObject* aObj, jsval aId, jsval* aVp)
{
  RZURLData* data = GetURLData(aCx, aObj);
  if (!data) return JS_FALSE;
  nsCAutoString r;
  if (!JSValToUTF8(aCx, *aVp, r)) return JS_FALSE;
  if (!r.IsEmpty() && r.CharAt(0) == '#') {
    r.Cut(0, 1);
  }
  nsCOMPtr<nsIURL> url(do_QueryInterface(data->uri));
  if (url) {
    url->SetRef(r);
  }
  return JS_TRUE;
}

static JSBool
URL_GetSearchParams(JSContext* aCx, JSObject* aObj, jsval aId, jsval* aVp)
{
  RZURLData* data = GetURLData(aCx, aObj);
  if (!data) return JS_FALSE;

  jsval cached = JSVAL_VOID;
  if (JS_GetReservedSlot(aCx, aObj, 0, &cached) &&
      JSVAL_IS_OBJECT(cached) && !JSVAL_IS_NULL(cached)) {
    *aVp = cached;
    return JS_TRUE;
  }

  JSObject* global = JS_GetGlobalForObject(aCx, aObj);
  JSObject* uspProto = nsnull;
  jsval ctorVal = JSVAL_VOID;
  if (JS_GetProperty(aCx, global, "URLSearchParams", &ctorVal) &&
      JSVAL_IS_OBJECT(ctorVal) && !JSVAL_IS_NULL(ctorVal)) {
    jsval protoVal = JSVAL_VOID;
    if (JS_GetProperty(aCx, JSVAL_TO_OBJECT(ctorVal), "prototype", &protoVal) &&
        JSVAL_IS_OBJECT(protoVal) && !JSVAL_IS_NULL(protoVal)) {
      uspProto = JSVAL_TO_OBJECT(protoVal);
    }
  }

  JSObject* spObj = JS_NewObject(aCx, &sUSPClass, uspProto, global);
  if (!spObj) return JS_FALSE;
  RZURLSearchParamsData* spData = new RZURLSearchParamsData();
  if (!spData) {
    JS_ReportOutOfMemory(aCx);
    return JS_FALSE;
  }
  nsCAutoString q;
  nsCOMPtr<nsIURL> url(do_QueryInterface(data->uri));
  if (url) {
    url->GetQuery(q);
  }
  spData->ParseQuery(q);
  JS_SetPrivate(aCx, spObj, spData);
  JS_SetReservedSlot(aCx, spObj, 0, OBJECT_TO_JSVAL(aObj));
  JS_SetReservedSlot(aCx, aObj, 0, OBJECT_TO_JSVAL(spObj));
  *aVp = OBJECT_TO_JSVAL(spObj);
  return JS_TRUE;
}

static JSBool
URL_ToString(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  return URL_GetHref(aCx, aObj, JSVAL_VOID, aRval);
}

static JSBool
URL_CanParse(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  if (aArgc < 1) {
    *aRval = JSVAL_FALSE;
    return JS_TRUE;
  }
  nsCAutoString urlStr;
  if (!JSValToUTF8(aCx, aArgv[0], urlStr)) return JS_FALSE;
  nsCOMPtr<nsIURI> baseURI;
  if (aArgc >= 2 && !JSVAL_IS_VOID(aArgv[1]) && !JSVAL_IS_NULL(aArgv[1])) {
    nsCAutoString baseStr;
    if (!JSValToUTF8(aCx, aArgv[1], baseStr)) return JS_FALSE;
    if (NS_FAILED(ParseNeckoURL(baseStr, nsnull, getter_AddRefs(baseURI)))) {
      *aRval = JSVAL_FALSE;
      return JS_TRUE;
    }
  }
  nsCOMPtr<nsIURI> uri;
  *aRval = NS_SUCCEEDED(ParseNeckoURL(urlStr, baseURI, getter_AddRefs(uri)))
         ? JSVAL_TRUE : JSVAL_FALSE;
  return JS_TRUE;
}

static JSPropertySpec sURLProps[] = {
  { "href",         0, JSPROP_ENUMERATE | JSPROP_SHARED, URL_GetHref,         URL_SetHref },
  { "origin",       0, JSPROP_ENUMERATE | JSPROP_SHARED | JSPROP_READONLY, URL_GetOrigin, nsnull },
  { "protocol",     0, JSPROP_ENUMERATE | JSPROP_SHARED, URL_GetProtocol,     URL_SetProtocol },
  { "username",     0, JSPROP_ENUMERATE | JSPROP_SHARED, URL_GetUsername,     URL_SetUsername },
  { "password",     0, JSPROP_ENUMERATE | JSPROP_SHARED, URL_GetPassword,     URL_SetPassword },
  { "host",         0, JSPROP_ENUMERATE | JSPROP_SHARED, URL_GetHost,         URL_SetHost },
  { "hostname",     0, JSPROP_ENUMERATE | JSPROP_SHARED, URL_GetHostname,     URL_SetHostname },
  { "port",         0, JSPROP_ENUMERATE | JSPROP_SHARED, URL_GetPort,         URL_SetPort },
  { "pathname",     0, JSPROP_ENUMERATE | JSPROP_SHARED, URL_GetPathname,     URL_SetPathname },
  { "search",       0, JSPROP_ENUMERATE | JSPROP_SHARED, URL_GetSearch,       URL_SetSearch },
  { "hash",         0, JSPROP_ENUMERATE | JSPROP_SHARED, URL_GetHash,         URL_SetHash },
  { "searchParams", 0, JSPROP_ENUMERATE | JSPROP_SHARED | JSPROP_READONLY, URL_GetSearchParams, nsnull },
  { nsnull, 0, 0, nsnull, nsnull }
};

static JSFunctionSpec sURLFuncs[] = {
  { "toString", URL_ToString, 0, 0, 0 },
  { "toJSON",   URL_ToString, 0, 0, 0 },
  { nsnull, nsnull, 0, 0, 0 }
};

static void RZInstallBlobCleanupHook(JSContext* aCx, JSObject* aGlobal);

/* RetroZilla (blob: URLs): compute the current window's
   "scheme://host[:port]" origin. */
static nsresult
RZGetWindowOrigin(JSContext* aCx, nsACString& aOrigin)
{
  aOrigin.Truncate();

  nsIScriptContext* sc = GetScriptContextFromJSContext(aCx);
  if (!sc) {
    return NS_ERROR_FAILURE;
  }
  nsCOMPtr<nsIScriptGlobalObject> sgo =
    do_QueryInterface(sc->GetGlobalObject());
  if (!sgo) {
    return NS_ERROR_FAILURE;
  }
  nsCOMPtr<nsIScriptObjectPrincipal> sop = do_QueryInterface(sgo);
  if (!sop) {
    return NS_ERROR_FAILURE;
  }
  nsCOMPtr<nsIPrincipal> principal = sop->GetPrincipal();
  if (!principal) {
    return NS_ERROR_FAILURE;
  }
  nsCOMPtr<nsIURI> uri;
  if (NS_FAILED(principal->GetURI(getter_AddRefs(uri))) || !uri) {
    return NS_ERROR_FAILURE;
  }

  nsCAutoString scheme, host;
  PRInt32 port = -1;
  if (NS_FAILED(uri->GetScheme(scheme)) ||
      NS_FAILED(uri->GetHost(host)) || host.IsEmpty()) {
    aOrigin.AssignLiteral("null");
    return NS_OK;
  }
  if (NS_FAILED(uri->GetPort(&port))) {
    port = -1;
  }
  aOrigin = scheme;
  aOrigin.Append("://");
  aOrigin.Append(host);
  if (port > 0 &&
      !((scheme.EqualsLiteral("http") && port == 80) ||
        (scheme.EqualsLiteral("https") && port == 443))) {
    char portBuf[16];
    PR_snprintf(portBuf, sizeof(portBuf), "%d", port);
    aOrigin.AppendLiteral(":");
    aOrigin.Append(portBuf);
  }
  return NS_OK;
}

/* RetroZilla (blob: URLs): random UUID-ish hex string for blob URLs. */
static void
RZGenerateBlobUUID(nsACString& aOut)
{
  static PRUint32 sCounter = 0;
  PRUint32 seed = (PRUint32)PR_Now() ^ (++sCounter * 2654435761u);
  static const char kHex[] = "0123456789abcdef";
  aOut.Truncate();
  PRInt32 i;
  for (i = 0; i < 32; i++) {
    if (i == 8 || i == 12 || i == 16 || i == 20) {
      aOut.Append('-');
    }
    seed = seed * 1103515245u + 12345u;
    aOut.Append(kHex[(seed >> 16) & 0xF]);
  }
}

/* static */ JSBool
URL_CreateObjectURL(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv,
                    jsval* aRval)
{
  if (aArgc < 1 || !JSVAL_IS_OBJECT(aArgv[0]) || JSVAL_IS_NULL(aArgv[0])) {
    JS_ReportError(aCx, "TypeError: createObjectURL expects a Blob");
    return JS_FALSE;
  }
  JSObject* blob = JSVAL_TO_OBJECT(aArgv[0]);

  jsval typeVal = JSVAL_VOID;
  if (!JS_GetProperty(aCx, blob, "type", &typeVal)) {
    return JS_FALSE;
  }
  nsCString data;
  nsCAutoString type;
  JSValToUTF8(aCx, typeVal, type);

  jsval bytesVal = JSVAL_VOID;
  PRBool gotBytes = PR_FALSE;
  if (JS_GetProperty(aCx, blob, "__bytes", &bytesVal) &&
      JSVAL_IS_OBJECT(bytesVal) && !JSVAL_IS_NULL(bytesVal)) {
    JSObject* bytesObj = JSVAL_TO_OBJECT(bytesVal);
    if (JS_IsTypedArrayObject(aCx, bytesObj)) {
      jsuint byteOffset = 0, byteLength = 0;
      PRUint8* raw = JS_GetViewData(aCx, bytesObj, &byteOffset, &byteLength);
      if (raw && byteLength > 0) {
        data.Assign(NS_REINTERPRET_CAST(const char*, raw), byteLength);
      } else {
        data.Truncate();
      }
      gotBytes = PR_TRUE;
    }
  }
  if (!gotBytes) {
    jsval dataVal = JSVAL_VOID;
    nsCAutoString dataAuto;
    if (!JS_GetProperty(aCx, blob, "__data", &dataVal) ||
        !JSValToUTF8(aCx, dataVal, dataAuto)) {
      return JS_FALSE;
    }
    data = dataAuto;
  }

  nsCAutoString origin;
  if (NS_FAILED(RZGetWindowOrigin(aCx, origin))) {
    JS_ReportError(aCx, "SecurityError: cannot determine document origin");
    return JS_FALSE;
  }

  nsCAutoString uuid;
  RZGenerateBlobUUID(uuid);

  nsCAutoString url;
  url.AssignLiteral("blob:");
  url.Append(origin);
  url.AppendLiteral("/");
  url.Append(uuid);

  nsresult rv = nsBlobURLRegistry::GetInstance()->Register(url, data, type);
  if (NS_FAILED(rv)) {
    JS_ReportError(aCx, "NS_ERROR_OUT_OF_MEMORY registering blob URL");
    return JS_FALSE;
  }

  /* Clean up this window's blob URLs on document unload. */
  {
    nsIScriptContext* sc = GetScriptContextFromJSContext(aCx);
    if (sc) {
      nsCOMPtr<nsIScriptGlobalObject> sgo =
        do_QueryInterface(sc->GetGlobalObject());
      JSObject* global = sgo ? sgo->GetGlobalJSObject() : nsnull;
      if (global) {
        RZInstallBlobCleanupHook(aCx, global);
      }
    }
  }

  JSString* s = UTF8ToJSString(aCx, url);
  if (!s) {
    return JS_FALSE;
  }
  *aRval = STRING_TO_JSVAL(s);
  return JS_TRUE;
}

/* static */ JSBool
URL_RevokeObjectURL(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv,
                    jsval* aRval)
{
  *aRval = JSVAL_VOID;
  if (aArgc < 1 || JSVAL_IS_VOID(aArgv[0]) || JSVAL_IS_NULL(aArgv[0])) {
    return JS_TRUE;
  }
  nsCAutoString url;
  if (!JSValToUTF8(aCx, aArgv[0], url)) {
    return JS_FALSE;
  }
  if (!url.IsEmpty()) {
    nsBlobURLRegistry::GetInstance()->Unregister(url);
  }
  return JS_TRUE;
}

/* static, hidden: revoke every blob URL of this window's origin.
   Called from the unload hook installed in InstallBuiltins. */
static JSBool
URL_RZRevokeAll(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv,
                jsval* aRval)
{
  *aRval = JSVAL_VOID;
  nsCAutoString origin;
  if (NS_SUCCEEDED(RZGetWindowOrigin(aCx, origin))) {
    nsBlobURLRegistry::GetInstance()->ClearForOrigin(origin);
  }
  return JS_TRUE;
}

static JSFunctionSpec sURLStaticFuncs[] = {
  { "canParse", URL_CanParse, 1, 0, 0 },
  { "createObjectURL", URL_CreateObjectURL, 1, 0, 0 },
  { "revokeObjectURL", URL_RevokeObjectURL, 1, 0, 0 },
  { "__rzRevokeAll", URL_RZRevokeAll, 0, 0, 0 },
  { nsnull, nsnull, 0, 0, 0 }
};

PRBool
nsDOMURL::InstallBuiltins(nsGlobalWindow* aWin, JSObject* aGlobal)
{
  nsIScriptContext* scx = aWin ? aWin->GetContextInternal() : nsnull;
  JSContext* cx = scx ? (JSContext*)scx->GetNativeContext() : nsnull;
  if (!cx || !aGlobal) {
    return PR_FALSE;
  }

  jsval existing = JSVAL_VOID;
  if (JS_GetProperty(cx, aGlobal, "URL", &existing) &&
      JSVAL_IS_OBJECT(existing) && !JSVAL_IS_NULL(existing)) {
    return PR_TRUE;
  }

  JSObject* uspProto = JS_InitClass(cx, aGlobal, nsnull, &sUSPClass,
                                    USP_Ctor, 1, sUSPProps, sUSPFuncs,
                                    nsnull, nsnull);
  if (!uspProto) {
    return PR_FALSE;
  }

  JSObject* urlProto = JS_InitClass(cx, aGlobal, nsnull, &sURLClass,
                                    URL_Ctor, 1, sURLProps, sURLFuncs,
                                    nsnull, sURLStaticFuncs);
  if (!urlProto) {
    return PR_FALSE;
  }

  return PR_TRUE;
}

/* RetroZilla (blob: URLs): install (once per window) an unload hook that
   revokes the window's blob URL registry entries.  Called from
   URL_CreateObjectURL, i.e. from a normal JS call context. */
static void
RZInstallBlobCleanupHook(JSContext* aCx, JSObject* aGlobal)
{
  static const char kBlobCleanupJS[] =
    "(function(){var w=window;"
    "if(!w.__rzBlobCleanupHooked){w.__rzBlobCleanupHooked=true;"
    "w.addEventListener('unload',function(){"
    "try{if(w.URL&&w.URL.__rzRevokeAll)w.URL.__rzRevokeAll();}catch(e){}"
    "},false);}})();";

  jsval flag = JSVAL_VOID;
  if (JS_GetProperty(aCx, aGlobal, "__rzBlobCleanupHooked", &flag) &&
      JSVAL_IS_BOOLEAN(flag) && JSVAL_TO_BOOLEAN(flag)) {
    return;
  }
  jsval trueVal = JSVAL_TRUE;
  JS_SetProperty(aCx, aGlobal, "__rzBlobCleanupHooked", &trueVal);

  nsIScriptContext* sc = GetScriptContextFromJSContext(aCx);
  if (sc) {
    nsCAutoString src(kBlobCleanupJS);
    nsString src16;
    src16.AssignWithConversion(src.get());
    sc->EvaluateString(src16, aGlobal, nsnull, "rz-blob-cleanup.js", 0, nsnull,
                       nsnull, nsnull);
  }
}
