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
 * The Original Code is RetroZilla local crash reporter code.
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

#ifndef nsCrashReporterWin_h___
#define nsCrashReporterWin_h___

#ifdef XP_WIN

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char gRZCrashHost[128] = { 0 };
static unsigned short gRZCrashPort = 0;
static char gRZExeDir[MAX_PATH] = { 0 };
static char gRZAutoSendEndpoint[256] = { 0 };
static int gRZAutoSend = 0;
static char gRZStartUrl[256] = { 0 };
static volatile LONG gRZInCrashHandler = 0;

static void
RZ_ParseHostPort(const char *aSpec)
{
  const char *colon;
  int hostLen;
  int portVal;

  if (!aSpec || !*aSpec)
    return;
  while (*aSpec == ' ' || *aSpec == '\t' || *aSpec == '\r' || *aSpec == '\n')
    ++aSpec;
  if (strncmp(aSpec, "http://", 7) == 0)
    aSpec += 7;

  colon = strchr(aSpec, ':');
  if (!colon)
    return;
  hostLen = (int)(colon - aSpec);
  if (hostLen <= 0 || hostLen >= (int)sizeof(gRZCrashHost))
    return;

  memcpy(gRZCrashHost, aSpec, (size_t)hostLen);
  gRZCrashHost[hostLen] = '\0';
  portVal = atoi(colon + 1);
  if (portVal > 0 && portVal <= 65535) {
    gRZCrashPort = (unsigned short)portVal;
  } else {
    gRZCrashHost[0] = '\0';
    gRZCrashPort = 0;
  }
}

typedef struct {
  DWORD dwSize;
  DWORD th32ModuleID;
  DWORD th32ProcessID;
  DWORD GlblcntUsage;
  DWORD ProccntUsage;
  BYTE *modBaseAddr;
  DWORD modBaseSize;
  HMODULE hModule;
  char szModule[256];
  char szExePath[MAX_PATH];
} RZ_MODULEENTRY32;

typedef HANDLE (WINAPI *RZ_CreateToolhelp32SnapshotFn)(DWORD, DWORD);
typedef BOOL (WINAPI *RZ_Module32Fn)(HANDLE, RZ_MODULEENTRY32 *);

static int
RZ_ResolveModuleOffset(DWORD aAddr, char *aModOut, int aModSize, DWORD *aOffsetOut)
{
  MEMORY_BASIC_INFORMATION mbi;
  char fullPath[MAX_PATH];
  const char *baseName;
  const char *slash;

  if (!aAddr || !aModOut || !aOffsetOut)
    return 0;

  /* Fast path: VirtualQuery + GetModuleFileNameA. Do not require
     mbi.Type == MEM_IMAGE because Win95/98/ME reports MEM_PRIVATE/MEM_MAPPED. */
  if (::VirtualQuery((LPCVOID)aAddr, &mbi, sizeof(mbi)) != 0 &&
      mbi.AllocationBase != NULL &&
      ::GetModuleFileNameA((HMODULE)mbi.AllocationBase, fullPath, sizeof(fullPath)) > 0) {
    baseName = fullPath;
    slash = strrchr(fullPath, '\\');
    if (slash && slash[1])
      baseName = slash + 1;
    strncpy(aModOut, baseName, (size_t)(aModSize - 1));
    aModOut[aModSize - 1] = '\0';
    *aOffsetOut = aAddr - (DWORD)mbi.AllocationBase;
    return 1;
  }

  /* Fallback for Win95/98/ME shared-arena DLLs: Toolhelp32 module walk. */
  {
    HMODULE hK32 = ::GetModuleHandleA("kernel32.dll");
    if (hK32) {
      RZ_CreateToolhelp32SnapshotFn pSnap =
        (RZ_CreateToolhelp32SnapshotFn)::GetProcAddress(hK32, "CreateToolhelp32Snapshot");
      RZ_Module32Fn pFirst =
        (RZ_Module32Fn)::GetProcAddress(hK32, "Module32First");
      RZ_Module32Fn pNext =
        (RZ_Module32Fn)::GetProcAddress(hK32, "Module32Next");
      if (pSnap && pFirst && pNext) {
        HANDLE hSnap = pSnap(0x00000008u /* TH32CS_SNAPMODULE */, 0);
        if (hSnap != INVALID_HANDLE_VALUE) {
          RZ_MODULEENTRY32 me;
          me.dwSize = sizeof(me);
          if (pFirst(hSnap, &me)) {
            do {
              DWORD base = (DWORD)me.modBaseAddr;
              if (aAddr >= base && aAddr < base + me.modBaseSize) {
                strncpy(aModOut, me.szModule, (size_t)(aModSize - 1));
                aModOut[aModSize - 1] = '\0';
                *aOffsetOut = aAddr - base;
                ::CloseHandle(hSnap);
                return 1;
              }
              me.dwSize = sizeof(me);
            } while (pNext(hSnap, &me));
          }
          ::CloseHandle(hSnap);
        }
      }
    }
  }
  return 0;
}

/* Dynamically load ws2_32.dll so retrozilla.exe gains zero link dependencies. */
static void
RZ_PostCrashReport(const char *aBody, int aBodyLen)
{
  typedef struct { unsigned char data[400]; } RZ_WSAData;
  typedef struct {
    short sin_family;
    unsigned short sin_port;
    unsigned long sin_addr;
    char sin_zero[8];
  } RZ_SockAddrIn;

  typedef int (WINAPI *WSAStartupFn)(WORD, void*);
  typedef int (WINAPI *WSACleanupFn)(void);
  typedef unsigned int (WINAPI *SocketFn)(int, int, int);
  typedef int (WINAPI *ConnectFn)(unsigned int, const void*, int);
  typedef int (WINAPI *SendFn)(unsigned int, const char*, int, int);
  typedef int (WINAPI *CloseSocketFn)(unsigned int);
  typedef int (WINAPI *SetSockOptFn)(unsigned int, int, int, const char*, int);
  typedef unsigned long (WINAPI *InetAddrFn)(const char*);
  typedef unsigned short (WINAPI *HtonsFn)(unsigned short);

  HMODULE hWs;
  WSAStartupFn pWSAStartup;
  WSACleanupFn pWSACleanup;
  SocketFn pSocket;
  ConnectFn pConnect;
  SendFn pSend;
  CloseSocketFn pClose;
  SetSockOptFn pSetSockOpt;
  InetAddrFn pInetAddr;
  HtonsFn pHtons;
  RZ_WSAData wsa;
  unsigned int sock;
  RZ_SockAddrIn addr;
  DWORD timeoutMs = 2000;
  char header[512];
  int hdrLen;

  if (!gRZCrashHost[0] || !gRZCrashPort || !aBody || aBodyLen <= 0)
    return;

  hWs = ::LoadLibraryA("ws2_32.dll");
  if (!hWs)
    return;

  pWSAStartup = (WSAStartupFn)::GetProcAddress(hWs, "WSAStartup");
  pWSACleanup = (WSACleanupFn)::GetProcAddress(hWs, "WSACleanup");
  pSocket     = (SocketFn)::GetProcAddress(hWs, "socket");
  pConnect    = (ConnectFn)::GetProcAddress(hWs, "connect");
  pSend       = (SendFn)::GetProcAddress(hWs, "send");
  pClose      = (CloseSocketFn)::GetProcAddress(hWs, "closesocket");
  pSetSockOpt = (SetSockOptFn)::GetProcAddress(hWs, "setsockopt");
  pInetAddr   = (InetAddrFn)::GetProcAddress(hWs, "inet_addr");
  pHtons      = (HtonsFn)::GetProcAddress(hWs, "htons");

  if (pWSAStartup && pSocket && pConnect && pSend && pClose && pInetAddr && pHtons) {
    if (pWSAStartup(0x0202, &wsa) == 0) {
      sock = pSocket(2 /* AF_INET */, 1 /* SOCK_STREAM */, 6 /* IPPROTO_TCP */);
      if (sock != (unsigned int)(~0)) {
        if (pSetSockOpt) {
          pSetSockOpt(sock, 0xFFFF /* SOL_SOCKET */, 0x1005 /* SO_SNDTIMEO */,
                      (const char *)&timeoutMs, sizeof(timeoutMs));
          pSetSockOpt(sock, 0xFFFF /* SOL_SOCKET */, 0x1006 /* SO_RCVTIMEO */,
                      (const char *)&timeoutMs, sizeof(timeoutMs));
        }
        memset(&addr, 0, sizeof(addr));
        addr.sin_family = 2; /* AF_INET */
        addr.sin_port = pHtons(gRZCrashPort);
        addr.sin_addr = pInetAddr(gRZCrashHost);
        if (addr.sin_addr != 0xFFFFFFFFu &&
            pConnect(sock, &addr, sizeof(addr)) == 0) {
          hdrLen = _snprintf(
            header, sizeof(header) - 1,
            "POST /crash HTTP/1.0\r\n"
            "Host: %s:%u\r\n"
            "Content-Type: text/plain\r\n"
            "Content-Length: %d\r\n"
            "Connection: close\r\n\r\n",
            gRZCrashHost, (unsigned int)gRZCrashPort, aBodyLen);
          if (hdrLen > 0) {
            pSend(sock, header, hdrLen, 0);
            pSend(sock, aBody, aBodyLen, 0);
          }
        }
        pClose(sock);
      }
      if (pWSACleanup)
        pWSACleanup();
    }
  }

  ::FreeLibrary(hWs);
}

static LONG WINAPI
RZ_UnhandledExceptionFilter(EXCEPTION_POINTERS *aEx)
{
  char report[4096];
  int pos = 0;
  char modName[128];
  DWORD modOff = 0;
  MEMORYSTATUS ms;
  char logPath[MAX_PATH];
  HANDLE hFile;
  DWORD written = 0;

  if (::InterlockedExchange(&gRZInCrashHandler, 1) != 0)
    return EXCEPTION_EXECUTE_HANDLER;

  ms.dwLength = sizeof(ms);
  ::GlobalMemoryStatus(&ms);

  if (aEx && aEx->ExceptionRecord && aEx->ContextRecord) {
    DWORD exCode = aEx->ExceptionRecord->ExceptionCode;
    DWORD exAddr = (DWORD)aEx->ExceptionRecord->ExceptionAddress;
    CONTEXT *ctx = aEx->ContextRecord;

#define RZ_CRASH_STR_H(x) #x
#define RZ_CRASH_STR(x)   RZ_CRASH_STR_H(x)

    if (RZ_ResolveModuleOffset(exAddr, modName, sizeof(modName), &modOff)) {
      pos += _snprintf(report + pos, sizeof(report) - pos - 1,
                       "AppName: retrozilla.exe\r\n"
#ifdef MOZ_APP_VERSION
                       "AppVersion: %s\r\n"
#endif
                       "ExceptionCode: 0x%08lX\r\n"
                       "FaultAddress: 0x%08lX\r\n"
                       "FaultModule: %s+0x%08lX\r\n",
#ifdef MOZ_APP_VERSION
                       RZ_CRASH_STR(MOZ_APP_VERSION),
#endif
                       exCode, exAddr, modName, modOff);
    } else {
      pos += _snprintf(report + pos, sizeof(report) - pos - 1,
                       "AppName: retrozilla.exe\r\n"
#ifdef MOZ_APP_VERSION
                       "AppVersion: %s\r\n"
#endif
                       "ExceptionCode: 0x%08lX\r\n"
                       "FaultAddress: 0x%08lX\r\n"
                       "FaultModule: unknown\r\n",
#ifdef MOZ_APP_VERSION
                       RZ_CRASH_STR(MOZ_APP_VERSION),
#endif
                       exCode, exAddr);
    }

    if (exCode == EXCEPTION_ACCESS_VIOLATION &&
        aEx->ExceptionRecord->NumberParameters >= 2) {
      DWORD avType = (DWORD)aEx->ExceptionRecord->ExceptionInformation[0];
      DWORD avAddr = (DWORD)aEx->ExceptionRecord->ExceptionInformation[1];
      pos += _snprintf(report + pos, sizeof(report) - pos - 1,
                       "AVType: %s (%lu)\r\n"
                       "AVAddress: 0x%08lX\r\n",
                       avType == 0 ? "read" : (avType == 1 ? "write" : "exec"),
                       (unsigned long)avType, avAddr);
    }

    pos += _snprintf(report + pos, sizeof(report) - pos - 1,
                     "RAM_MB: free=%lu total=%lu\r\n"
                     "RemoteSession: %d\r\n",
                     (unsigned long)(ms.dwAvailPhys / (1024u * 1024u)),
                     (unsigned long)(ms.dwTotalPhys / (1024u * 1024u)),
                     ::GetSystemMetrics(0x1000) ? 1 : 0);
    if (gRZAutoSend && gRZStartUrl[0]) {
      pos += _snprintf(report + pos, sizeof(report) - pos - 1,
                       "URL: %s\r\n", gRZStartUrl);
    }

#ifdef _M_IX86
    pos += _snprintf(report + pos, sizeof(report) - pos - 1,
                     "Registers: EIP=0x%08lX ESP=0x%08lX EBP=0x%08lX "
                     "EAX=0x%08lX EBX=0x%08lX ECX=0x%08lX EDX=0x%08lX "
                     "ESI=0x%08lX EDI=0x%08lX\r\n"
                     "StackFrames:\r\n",
                     ctx->Eip, ctx->Esp, ctx->Ebp,
                     ctx->Eax, ctx->Ebx, ctx->Ecx, ctx->Edx,
                     ctx->Esi, ctx->Edi);

    /* Scan raw stack for return addresses inside loaded PE modules
       (works even with -fomit-frame-pointer). */
    {
      DWORD *sp = (DWORD *)ctx->Esp;
      int scanned = 0;
      int found = 0;
      while (scanned < 128 && found < 20 && pos < (int)sizeof(report) - 160) {
        if (::IsBadReadPtr(sp + scanned, sizeof(DWORD)))
          break;
        {
          DWORD cand = sp[scanned];
          if (cand >= 0x00400000u &&
              RZ_ResolveModuleOffset(cand, modName, sizeof(modName), &modOff)) {
            pos += _snprintf(report + pos, sizeof(report) - pos - 1,
                             "  #%02d %s+0x%08lX (0x%08lX)\r\n",
                             found, modName, modOff, cand);
            ++found;
          }
        }
        ++scanned;
      }
    }
#endif
  } else {
    pos += _snprintf(report, sizeof(report) - 1, "AppName: retrozilla.exe\r\nException: unknown\r\n");
  }

  report[sizeof(report) - 1] = '\0';
  if (pos < 0) pos = 0;
  if (pos >= (int)sizeof(report)) pos = (int)sizeof(report) - 1;

  /* Write local copy next to retrozilla.exe */
  if (gRZExeDir[0]) {
    _snprintf(logPath, sizeof(logPath) - 1, "%s\\last-crash.txt", gRZExeDir);
    logPath[sizeof(logPath) - 1] = '\0';
    hFile = ::CreateFileA(logPath, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile != INVALID_HANDLE_VALUE) {
      ::WriteFile(hFile, report, (DWORD)pos, &written, NULL);
      ::CloseHandle(hFile);
    }
  }

  if (gRZCrashHost[0] && gRZCrashPort) {
    RZ_PostCrashReport(report, pos);
  } else if (gRZExeDir[0]) {
    /* Launch out-of-process crash reporter (opt-in dialog by default;
       --auto-send only when test fleet drops crash-autosend.txt). */
    char cmdLine[MAX_PATH * 2 + 320];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    memset(&pi, 0, sizeof(pi));
    if (gRZAutoSend && gRZAutoSendEndpoint[0]) {
      _snprintf(cmdLine, sizeof(cmdLine) - 1,
                "\"%s\\relict-crash.exe\" \"%s\" --endpoint \"%s\" --auto-send",
                gRZExeDir, logPath, gRZAutoSendEndpoint);
    } else if (gRZAutoSend) {
      _snprintf(cmdLine, sizeof(cmdLine) - 1,
                "\"%s\\relict-crash.exe\" \"%s\" --auto-send",
                gRZExeDir, logPath);
    } else {
      _snprintf(cmdLine, sizeof(cmdLine) - 1,
                "\"%s\\relict-crash.exe\" \"%s\"", gRZExeDir, logPath);
    }
    cmdLine[sizeof(cmdLine) - 1] = '\0';
    if (::CreateProcessA(NULL, cmdLine, NULL, NULL, FALSE, 0, NULL, gRZExeDir, &si, &pi)) {
      ::CloseHandle(pi.hThread);
      ::CloseHandle(pi.hProcess);
    }
  }
  return EXCEPTION_EXECUTE_HANDLER;
}

static void
RZ_InstallCrashReporter(void)
{
  char exePath[MAX_PATH];
  char *slash;
  const char *envHost;

  if (::GetModuleFileNameA(NULL, exePath, sizeof(exePath)) > 0) {
    slash = strrchr(exePath, '\\');
    if (slash) {
      *slash = '\0';
      strncpy(gRZExeDir, exePath, sizeof(gRZExeDir) - 1);
      gRZExeDir[sizeof(gRZExeDir) - 1] = '\0';
    }
  }

  envHost = getenv("RETROZILLA_CRASH_HOST");
  if (envHost && *envHost) {
    RZ_ParseHostPort(envHost);
  }

  if (!gRZCrashHost[0] && gRZExeDir[0]) {
    char cfgPath[MAX_PATH];
    FILE *fp;
    _snprintf(cfgPath, sizeof(cfgPath) - 1, "%s\\crash-collector.txt", gRZExeDir);
    cfgPath[sizeof(cfgPath) - 1] = '\0';
    fp = fopen(cfgPath, "rb");
    if (fp) {
      char line[160];
      if (fgets(line, sizeof(line), fp)) {
        RZ_ParseHostPort(line);
      }
      fclose(fp);
    }
  }

  if (gRZExeDir[0]) {
    char autoPath[MAX_PATH];
    FILE *afp;
    _snprintf(autoPath, sizeof(autoPath) - 1, "%s\\crash-autosend.txt", gRZExeDir);
    autoPath[sizeof(autoPath) - 1] = '\0';
    afp = fopen(autoPath, "rb");
    if (afp) {
      char line[256];
      gRZAutoSend = 1;
      if (fgets(line, sizeof(line), afp)) {
        int len = (int)strlen(line);
        while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == '\n' ||
                           line[len - 1] == ' '  || line[len - 1] == '\t')) {
          line[--len] = '\0';
        }
        if (strncmp(line, "http://", 7) == 0 || strncmp(line, "https://", 8) == 0) {
          strncpy(gRZAutoSendEndpoint, line, sizeof(gRZAutoSendEndpoint) - 1);
          gRZAutoSendEndpoint[sizeof(gRZAutoSendEndpoint) - 1] = '\0';
        }
      }
      fclose(afp);
    }
  }

  /* Capture startup http(s) URL (without query/fragment) only in automated QA
     mode (crash-autosend.txt present), never in public user crash reports. */
  if (gRZAutoSend) {
    const char *cl = ::GetCommandLineA();
    if (cl) {
      const char *u = strstr(cl, "https://");
      if (!u) u = strstr(cl, "http://");
      if (u) {
        int j = 0;
        while (u[j] && u[j] != ' ' && u[j] != '"' && u[j] != '\t' &&
               u[j] != '?' && u[j] != '#' &&
               j < (int)sizeof(gRZStartUrl) - 1) {
          gRZStartUrl[j] = u[j];
          ++j;
        }
        gRZStartUrl[j] = '\0';
      }
    }
  }

  {
    const char *disableEnv = getenv("RELICT_DISABLE_CRASH_REPORTER");
    if (!disableEnv || strcmp(disableEnv, "1") != 0) {
      ::SetUnhandledExceptionFilter(RZ_UnhandledExceptionFilter);
    }
  }
}

#endif /* XP_WIN */

#endif /* nsCrashReporterWin_h___ */
