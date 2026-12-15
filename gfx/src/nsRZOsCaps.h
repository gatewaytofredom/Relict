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
 * The Original Code is RetroZilla centralized OS capability dispatch.
 *
 * Contributor(s):
 *   RetroZilla Contributors
 *
 * Alternatively, the contents of this file may be used under the terms of
 * either the GNU General Public License Version 2 or later (the "GPL"), or
 * the GNU Lesser General Public License Version 2.1 or later (the "LGPL"),
 * in which case the provisions of the GPL or the LGPL are applicable instead
 * of those above.
 * ***** END LICENSE BLOCK ***** */

#ifndef nsRZOsCaps_h___
#define nsRZOsCaps_h___

#include "gfxCore.h"
#include "rz_os_caps.h"

#ifdef XP_WIN
#include <windows.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

#ifdef XP_WIN
typedef struct RZ_BLENDFUNCTION {
  BYTE BlendOp;
  BYTE BlendFlags;
  BYTE SourceConstantAlpha;
  BYTE AlphaFormat;
} RZ_BLENDFUNCTION;

typedef LONG   (WINAPI *RZ_RtlGetVersionFn)(void*);
typedef BOOL   (WINAPI *RZ_GlobalMemoryStatusExFn)(void*);
typedef BOOL   (WINAPI *RZ_IsProcessorFeaturePresentFn)(DWORD);
typedef BOOL   (WINAPI *RZ_SetProcessWorkingSetSizeFn)(HANDLE, SIZE_T, SIZE_T);
typedef BOOL   (WINAPI *RZ_AlphaBlendFn)(HDC, int, int, int, int,
                                         HDC, int, int, int, int,
                                         RZ_BLENDFUNCTION);
typedef BOOL   (WINAPI *RZ_UpdateLayeredWindowFn)(HWND, HDC, POINT*, SIZE*,
                                                  HDC, POINT*, COLORREF,
                                                  void*, DWORD);
typedef HANDLE (WINAPI *RZ_MonitorFromWindowFn)(HWND, DWORD);
typedef HANDLE (WINAPI *RZ_OpenThemeDataFn)(HWND, LPCWSTR);
typedef BOOL   (WINAPI *RZ_SetProcessDEPPolicyFn)(DWORD);
typedef BOOL   (WINAPI *RZ_HeapSetInformationFn)(HANDLE, int, PVOID, SIZE_T);
typedef BOOL   (WINAPI *RZ_SetDllDirectoryAFn)(LPCSTR);
typedef BOOL   (WINAPI *RZ_CreateRestrictedTokenFn)(HANDLE, DWORD, DWORD, void*,
                                                    DWORD, void*, DWORD, void*,
                                                    PHANDLE);
typedef HANDLE (WINAPI *RZ_CreateJobObjectAFn)(LPSECURITY_ATTRIBUTES, LPCSTR);

typedef struct RZOsProcTable {
  RZ_RtlGetVersionFn              pRtlGetVersion;
  RZ_GlobalMemoryStatusExFn       pGlobalMemoryStatusEx;
  RZ_IsProcessorFeaturePresentFn  pIsProcessorFeaturePresent;
  RZ_SetProcessWorkingSetSizeFn   pSetProcessWorkingSetSize;
  RZ_AlphaBlendFn                 pAlphaBlend;
  RZ_UpdateLayeredWindowFn        pUpdateLayeredWindow;
  RZ_MonitorFromWindowFn          pMonitorFromWindow;
  RZ_OpenThemeDataFn              pOpenThemeData;
  RZ_SetProcessDEPPolicyFn        pSetProcessDEPPolicy;
  RZ_HeapSetInformationFn         pHeapSetInformation;
  RZ_SetDllDirectoryAFn           pSetDllDirectoryA;
  RZ_CreateRestrictedTokenFn      pCreateRestrictedToken;
  RZ_CreateJobObjectAFn           pCreateJobObjectA;
} RZOsProcTable;

NS_GFX_(const RZOsProcTable*) RZ_GetOsProcTable(void);

/* Records and queries whether Win32 confinement has applied SetDllDirectoryA(""). */
NS_GFX_(void)   RZ_SetWin32DllDirHardened(PRBool aHardened);
NS_GFX_(PRBool) RZ_IsWin32DllDirHardened(void);
#endif /* XP_WIN */

/* Returns the cached host OS capability profile (initialized once). */
NS_GFX_(const RZOsCaps*) RZ_GetOsCaps(void);

/* Returns PR_TRUE if the specified RZ_OS_API_* flag is supported. */
NS_GFX_(PRBool) RZ_HasOsApi(PRUint32 aApiFlag);

/* Returns the detected RZ_OS_TIER_* value. */
NS_GFX_(PRUint32) RZ_GetOsTier(void);

/* Trims the current process working set if RZ_OS_API_WS_TRIM is available. */
NS_GFX_(PRBool) RZ_TrimProcessWorkingSet(void);

#ifdef __cplusplus
}
#endif

#endif /* nsRZOsCaps_h___ */
