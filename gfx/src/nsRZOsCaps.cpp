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

#include "nsRZOsCaps.h"
#include "prsystem.h"
#include "prlong.h"
#include <string.h>

#ifdef __linux__
#include <errno.h>
#include <unistd.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#endif

static PRInt32  gOsCapsProbed = 0;
static RZOsCaps gOsCaps;

#ifdef XP_WIN
static RZOsProcTable gOsProcTable;
static PRBool gWin32DllDirHardened = PR_FALSE;

typedef struct RZ_RTL_OSVERSIONINFOEXW {
  DWORD dwOSVersionInfoSize;
  DWORD dwMajorVersion;
  DWORD dwMinorVersion;
  DWORD dwBuildNumber;
  DWORD dwPlatformId;
  WCHAR szCSDVersion[128];
  WORD  wServicePackMajor;
  WORD  wServicePackMinor;
  WORD  wSuiteMask;
  BYTE  wProductType;
  BYTE  wReserved;
} RZ_RTL_OSVERSIONINFOEXW;

typedef struct RZ_MEMORYSTATUSEX {
  DWORD     dwLength;
  DWORD     dwMemoryLoad;
  DWORDLONG ullTotalPhys;
  DWORDLONG ullAvailPhys;
  DWORDLONG ullTotalPageFile;
  DWORDLONG ullAvailPageFile;
  DWORDLONG ullTotalVirtual;
  DWORDLONG ullAvailVirtual;
  DWORDLONG ullAvailExtendedVirtual;
} RZ_MEMORYSTATUSEX;

static HMODULE
RZ_GetOrLoadDll(const char *aName)
{
  HMODULE h = ::GetModuleHandleA(aName);
  if (!h) {
    h = ::LoadLibraryA(aName);
  }
  return h;
}
#endif /* XP_WIN */

static void
RZ_EnsureOsCapsProbed(void)
{
  if (gOsCapsProbed) {
    return;
  }
  gOsCapsProbed = 1;
  memset(&gOsCaps, 0, sizeof(gOsCaps));
  gOsCaps.is_64bit = (sizeof(void*) == 8) ? 1u : 0u;
  gOsCaps.os_name = "unknown";

#ifdef XP_WIN
  memset(&gOsProcTable, 0, sizeof(gOsProcTable));

  {
    HMODULE hNtdll = ::GetModuleHandleA("ntdll.dll");
    HMODULE hKernel32 = ::GetModuleHandleA("kernel32.dll");
    PRBool gotVersion = PR_FALSE;

    if (hNtdll) {
      gOsProcTable.pRtlGetVersion =
        (RZ_RtlGetVersionFn)::GetProcAddress(hNtdll, "RtlGetVersion");
      if (gOsProcTable.pRtlGetVersion) {
        RZ_RTL_OSVERSIONINFOEXW verW;
        memset(&verW, 0, sizeof(verW));
        verW.dwOSVersionInfoSize = sizeof(verW);
        if (gOsProcTable.pRtlGetVersion(&verW) == 0) {
          rz_os_classify_win32_version(&gOsCaps,
                                       verW.dwPlatformId,
                                       verW.dwMajorVersion,
                                       verW.dwMinorVersion,
                                       verW.dwBuildNumber);
          gotVersion = PR_TRUE;
        } else {
          /* Retry with RTL_OSVERSIONINFOW size (276 bytes). */
          memset(&verW, 0, sizeof(verW));
          verW.dwOSVersionInfoSize = (DWORD)(sizeof(DWORD) * 5 + sizeof(WCHAR) * 128);
          if (gOsProcTable.pRtlGetVersion(&verW) == 0) {
            rz_os_classify_win32_version(&gOsCaps,
                                         verW.dwPlatformId,
                                         verW.dwMajorVersion,
                                         verW.dwMinorVersion,
                                         verW.dwBuildNumber);
            gotVersion = PR_TRUE;
          }
        }
      }
    }

    if (!gotVersion) {
      OSVERSIONINFOA osvi;
      memset(&osvi, 0, sizeof(osvi));
      osvi.dwOSVersionInfoSize = sizeof(osvi);
      if (::GetVersionExA(&osvi)) {
        rz_os_classify_win32_version(&gOsCaps,
                                     osvi.dwPlatformId,
                                     osvi.dwMajorVersion,
                                     osvi.dwMinorVersion,
                                     osvi.dwBuildNumber);
      }
    }

    if (hKernel32) {
      gOsProcTable.pGlobalMemoryStatusEx =
        (RZ_GlobalMemoryStatusExFn)::GetProcAddress(hKernel32, "GlobalMemoryStatusEx");
      gOsProcTable.pIsProcessorFeaturePresent =
        (RZ_IsProcessorFeaturePresentFn)::GetProcAddress(hKernel32, "IsProcessorFeaturePresent");
      gOsProcTable.pSetProcessWorkingSetSize =
        (RZ_SetProcessWorkingSetSizeFn)::GetProcAddress(hKernel32, "SetProcessWorkingSetSize");
      gOsProcTable.pSetProcessDEPPolicy =
        (RZ_SetProcessDEPPolicyFn)::GetProcAddress(hKernel32, "SetProcessDEPPolicy");
      gOsProcTable.pHeapSetInformation =
        (RZ_HeapSetInformationFn)::GetProcAddress(hKernel32, "HeapSetInformation");
      gOsProcTable.pSetDllDirectoryA =
        (RZ_SetDllDirectoryAFn)::GetProcAddress(hKernel32, "SetDllDirectoryA");
      gOsProcTable.pCreateJobObjectA =
        (RZ_CreateJobObjectAFn)::GetProcAddress(hKernel32, "CreateJobObjectA");

      if (gOsProcTable.pGlobalMemoryStatusEx) {
        gOsCaps.api_flags |= RZ_OS_API_GLOBAL_MEM_EX;
      }
      if (gOsProcTable.pIsProcessorFeaturePresent) {
        gOsCaps.api_flags |= RZ_OS_API_IS_PROC_FEATURE;
      }
      if (gOsProcTable.pSetProcessWorkingSetSize) {
        gOsCaps.api_flags |= RZ_OS_API_WS_TRIM;
      }
      if (gOsProcTable.pSetProcessDEPPolicy) {
        gOsCaps.api_flags |= RZ_OS_API_DEP_POLICY;
      }
      if (gOsProcTable.pHeapSetInformation) {
        gOsCaps.api_flags |= RZ_OS_API_HEAP_CORRUPT_TERM;
      }
      if (gOsProcTable.pCreateJobObjectA) {
        gOsCaps.api_flags |= RZ_OS_API_JOB_OBJECT;
      }
    }

    /* Physical RAM via GlobalMemoryStatusEx (fixes 2GB/4GB cap) with
     * fallback to Win95-standard GlobalMemoryStatus. */
    {
      PRBool gotMem = PR_FALSE;
      if (gOsProcTable.pGlobalMemoryStatusEx) {
        RZ_MEMORYSTATUSEX msEx;
        memset(&msEx, 0, sizeof(msEx));
        msEx.dwLength = sizeof(msEx);
        if (gOsProcTable.pGlobalMemoryStatusEx(&msEx) && msEx.ullTotalPhys > 0) {
          DWORDLONG mb = (msEx.ullTotalPhys + (DWORDLONG)(512u * 1024u)) /
                         (DWORDLONG)(1024u * 1024u);
          gOsCaps.phys_ram_mb = (unsigned int)mb;
          gotMem = PR_TRUE;
        }
      }
      if (!gotMem) {
        MEMORYSTATUS ms;
        memset(&ms, 0, sizeof(ms));
        ms.dwLength = sizeof(ms);
        ::GlobalMemoryStatus(&ms);
        if (ms.dwTotalPhys > 0) {
          gOsCaps.phys_ram_mb =
            (unsigned int)((ms.dwTotalPhys + (512u * 1024u)) / (1024u * 1024u));
        }
      }
    }

    /* advapi32!CreateRestrictedToken */
    {
      HMODULE hAdvapi = RZ_GetOrLoadDll("advapi32.dll");
      if (hAdvapi) {
        gOsProcTable.pCreateRestrictedToken =
          (RZ_CreateRestrictedTokenFn)::GetProcAddress(hAdvapi, "CreateRestrictedToken");
        if (gOsProcTable.pCreateRestrictedToken) {
          gOsCaps.api_flags |= RZ_OS_API_RESTRICTED_TOKEN;
        }
      }
    }

    /* user32 / gdi32 probes (dynamically resolved for zero link deps). */
    {
      typedef int  (WINAPI *GetSystemMetricsFn)(int);
      typedef HDC  (WINAPI *GetDCFn)(HWND);
      typedef int  (WINAPI *ReleaseDCFn)(HWND, HDC);
      typedef int  (WINAPI *GetDeviceCapsFn)(HDC, int);

      HMODULE hUser32 = RZ_GetOrLoadDll("user32.dll");
      if (hUser32) {
        GetSystemMetricsFn pGetSystemMetrics =
          (GetSystemMetricsFn)::GetProcAddress(hUser32, "GetSystemMetrics");
        if (pGetSystemMetrics) {
          /* SM_REMOTESESSION == 0x1000; safely returns 0 on Win95/98/ME/NT4. */
          gOsCaps.is_remote = pGetSystemMetrics(0x1000) ? 1u : 0u;
        }

        gOsProcTable.pUpdateLayeredWindow =
          (RZ_UpdateLayeredWindowFn)::GetProcAddress(hUser32, "UpdateLayeredWindow");
        if (gOsProcTable.pUpdateLayeredWindow) {
          gOsCaps.api_flags |= RZ_OS_API_LAYERED_WINDOW;
        }

        gOsProcTable.pMonitorFromWindow =
          (RZ_MonitorFromWindowFn)::GetProcAddress(hUser32, "MonitorFromWindow");
        if (gOsProcTable.pMonitorFromWindow) {
          gOsCaps.api_flags |= RZ_OS_API_MULTI_MONITOR;
        }

        GetDCFn pGetDC = (GetDCFn)::GetProcAddress(hUser32, "GetDC");
        ReleaseDCFn pReleaseDC = (ReleaseDCFn)::GetProcAddress(hUser32, "ReleaseDC");
        HMODULE hGdi32 = RZ_GetOrLoadDll("gdi32.dll");
        if (pGetDC && pReleaseDC && hGdi32) {
          GetDeviceCapsFn pGetDeviceCaps =
            (GetDeviceCapsFn)::GetProcAddress(hGdi32, "GetDeviceCaps");
          if (pGetDeviceCaps) {
            HDC hdc = pGetDC(NULL);
            if (hdc) {
              /* BITSPIXEL == 12 */
              int bpp = pGetDeviceCaps(hdc, 12);
              if (bpp > 0) {
                gOsCaps.display_bpp = (unsigned int)bpp;
              }
              pReleaseDC(NULL, hdc);
            }
          }
        }
      }
    }

    /* msimg32!AlphaBlend (Win98+ / Win2K+) */
    if (gOsCaps.os_tier >= RZ_OS_TIER_WIN98_ME &&
        gOsCaps.os_tier != RZ_OS_TIER_WINNT4) {
      HMODULE hMsimg = RZ_GetOrLoadDll("msimg32.dll");
      if (hMsimg) {
        gOsProcTable.pAlphaBlend =
          (RZ_AlphaBlendFn)::GetProcAddress(hMsimg, "AlphaBlend");
        if (gOsProcTable.pAlphaBlend) {
          gOsCaps.api_flags |= RZ_OS_API_ALPHA_BLEND;
        }
      }
    }

    /* uxtheme!OpenThemeData (WinXP+) */
    if (gOsCaps.os_tier >= RZ_OS_TIER_WINXP) {
      HMODULE hUxtheme = RZ_GetOrLoadDll("uxtheme.dll");
      if (hUxtheme) {
        gOsProcTable.pOpenThemeData =
          (RZ_OpenThemeDataFn)::GetProcAddress(hUxtheme, "OpenThemeData");
        if (gOsProcTable.pOpenThemeData) {
          gOsCaps.api_flags |= RZ_OS_API_UXTHEME;
        }
      }
    }
  }
#else /* !XP_WIN */
  {
    PRUint64 bytes = PR_GetPhysicalMemorySize();
    if (LL_CMP(bytes, >, LL_ZERO)) {
      PRUint64 mb;
      LL_SHR(mb, bytes, 20);
      LL_L2UI(gOsCaps.phys_ram_mb, mb);
    }

#ifdef __linux__
    gOsCaps.os_tier = RZ_OS_TIER_LINUX;
    gOsCaps.os_name = rz_os_tier_name(RZ_OS_TIER_LINUX);
#ifdef PR_GET_SECCOMP
    if (prctl(PR_GET_SECCOMP, 0, 0, 0, 0) >= 0) {
      gOsCaps.api_flags |= RZ_OS_API_LINUX_SECCOMP;
    }
#endif
#ifdef __NR_landlock_create_ruleset
    if (syscall(__NR_landlock_create_ruleset, (void*)0, 0, 1u) >= 0) {
      gOsCaps.api_flags |= RZ_OS_API_LINUX_LANDLOCK;
    }
#endif
#endif /* __linux__ */
  }
#endif /* XP_WIN */
}

extern "C" NS_GFX_(const RZOsCaps*)
RZ_GetOsCaps(void)
{
  RZ_EnsureOsCapsProbed();
  return &gOsCaps;
}

extern "C" NS_GFX_(PRBool)
RZ_HasOsApi(PRUint32 aApiFlag)
{
  RZ_EnsureOsCapsProbed();
  return (gOsCaps.api_flags & aApiFlag) == aApiFlag ? PR_TRUE : PR_FALSE;
}

extern "C" NS_GFX_(PRUint32)
RZ_GetOsTier(void)
{
  RZ_EnsureOsCapsProbed();
  return gOsCaps.os_tier;
}

#ifdef XP_WIN
extern "C" NS_GFX_(const RZOsProcTable*)
RZ_GetOsProcTable(void)
{
  RZ_EnsureOsCapsProbed();
  return &gOsProcTable;
}

extern "C" NS_GFX_(void)
RZ_SetWin32DllDirHardened(PRBool aHardened)
{
  gWin32DllDirHardened = aHardened ? PR_TRUE : PR_FALSE;
}

extern "C" NS_GFX_(PRBool)
RZ_IsWin32DllDirHardened(void)
{
  return gWin32DllDirHardened;
}
#endif

extern "C" NS_GFX_(PRBool)
RZ_TrimProcessWorkingSet(void)
{
  RZ_EnsureOsCapsProbed();
#ifdef XP_WIN
  if ((gOsCaps.api_flags & RZ_OS_API_WS_TRIM) &&
      gOsProcTable.pSetProcessWorkingSetSize) {
    return gOsProcTable.pSetProcessWorkingSetSize(::GetCurrentProcess(),
                                                 (SIZE_T)-1,
                                                 (SIZE_T)-1)
             ? PR_TRUE : PR_FALSE;
  }
#endif
  return PR_FALSE;
}
