/* -*- Mode: C; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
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
 * The Original Code is Relict out-of-process Windows crash reporter.
 *
 * Contributor(s):
 *   Relict Contributors
 *
 * Alternatively, the contents of this file may be used under the terms of
 * either the GNU General Public License Version 2 or later (the "GPL"), or
 * the GNU Lesser General Public License Version 2.1 or later (the "LGPL"),
 * in which case the provisions of the GPL or the LGPL are applicable instead
 * of those above.
 * ***** END LICENSE BLOCK ***** */

/*
 * relict-crash.exe - Out-of-process opt-in crash reporter for Windows 95/98/XP.
 *
 * Strict C89, zero SSE, Win95 OSR2 API floor (kernel32, user32, gdi32).
 * Loads bundled nspr4.dll, nss3.dll, ssl3.dll, and nssckbi.dll dynamically
 * so TLS 1.2/1.3 HTTPS works even on Windows 95 OSR2 and Windows 98 SE.
 *
 * Usage:
 *   relict-crash.exe <crash_report_path> [--endpoint <url>] [--auto-send]
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEFAULT_ENDPOINT "https://relict-crash-report.laindex.net/v1/crash"
#define MAX_REPORT_BYTES 15360

#define IDC_EDIT_REPORT 1001
#define IDC_BTN_SEND    1002
#define IDC_BTN_CLOSE   1003
#define IDC_LBL_STATUS  1004

/* NSPR / NSS constants (from prio.h / ssl.h) */
#define RZ_PR_AF_INET               2
#define RZ_PR_USER_THREAD           0
#define RZ_PR_PRIORITY_NORMAL       1
#define RZ_SSL_SECURITY             1
#define RZ_SSL_HANDSHAKE_AS_CLIENT  5
#define RZ_SSL_ENABLE_SSL2          7
#define RZ_SSL_ENABLE_SSL3          8
#define RZ_SSL_ENABLE_TLS           13

typedef void *PRFileDescPtr;
typedef unsigned int PRUint32;
typedef int PRInt32;
typedef short PRInt16;
typedef unsigned short PRUint16;
typedef int PRStatus;

typedef struct {
    char *h_name;
    char **h_aliases;
    PRInt16 h_addrtype;
    PRInt16 h_length;
    char **h_addr_list;
} RZ_PRHostEnt;

typedef struct {
    unsigned char raw[128];
} RZ_PRNetAddr;

typedef void (*PR_InitFn)(int, int, unsigned int);
typedef PRFileDescPtr (*PR_OpenTCPSocketFn)(int);
typedef PRStatus (*PR_GetHostByNameFn)(const char *, char *, int, RZ_PRHostEnt *);
typedef PRInt32 (*PR_EnumerateHostEntFn)(PRInt32, const RZ_PRHostEnt *, PRUint16, RZ_PRNetAddr *);
typedef PRStatus (*PR_ConnectFn)(PRFileDescPtr, const RZ_PRNetAddr *, PRUint32);
typedef PRInt32 (*PR_WriteFn)(PRFileDescPtr, const void *, PRInt32);
typedef PRInt32 (*PR_ReadFn)(PRFileDescPtr, void *, PRInt32);
typedef PRStatus (*PR_CloseFn)(PRFileDescPtr);
typedef PRUint32 (*PR_MillisecondsToIntervalFn)(PRUint32);
typedef PRInt32 (*PR_GetErrorFn)(void);

typedef int (*NSS_NoDB_InitFn)(const char *);
typedef int (*NSS_ShutdownFn)(void);
typedef void *(*SECMOD_LoadUserModuleFn)(char *, void *, int);
typedef int (*NSS_SetDomesticPolicyFn)(void);

typedef PRFileDescPtr (*SSL_ImportFDFn)(PRFileDescPtr, PRFileDescPtr);
typedef int (*SSL_OptionSetFn)(PRFileDescPtr, PRInt32, PRInt32);
typedef int (*SSL_SetURLFn)(PRFileDescPtr, const char *);
typedef int (*SSL_ResetHandshakeFn)(PRFileDescPtr, int);
typedef int (*SSL_ForceHandshakeFn)(PRFileDescPtr);

static char g_report_buf[MAX_REPORT_BYTES + 1];
static int g_report_len = 0;
static char g_endpoint[256] = DEFAULT_ENDPOINT;
static char g_exe_dir[MAX_PATH] = { 0 };
static int g_auto_send = 0;
static int g_sent_ok = 0;

static HWND g_hwnd_main = NULL;
static HWND g_hwnd_status = NULL;
static HWND g_hwnd_send = NULL;
static HWND g_hwnd_close = NULL;

static int parse_url(const char *url, int *is_https, char *host, int host_sz,
                     unsigned short *port, char *path, int path_sz)
{
    const char *p = url;
    const char *slash;
    const char *colon;
    int hlen;

    if (strncmp(p, "https://", 8) == 0) {
        *is_https = 1;
        *port = 443;
        p += 8;
    } else if (strncmp(p, "http://", 7) == 0) {
        *is_https = 0;
        *port = 80;
        p += 7;
    } else {
        return 0;
    }

    slash = strchr(p, '/');
    if (slash) {
        strncpy(path, slash, (size_t)(path_sz - 1));
        path[path_sz - 1] = '\0';
        hlen = (int)(slash - p);
    } else {
        strncpy(path, "/v1/crash", (size_t)(path_sz - 1));
        path[path_sz - 1] = '\0';
        hlen = (int)strlen(p);
    }

    colon = strchr(p, ':');
    if (colon && (!slash || colon < slash)) {
        int pv = atoi(colon + 1);
        if (pv <= 0 || pv > 65535) {
            return 0;
        }
        *port = (unsigned short)pv;
        hlen = (int)(colon - p);
    }

    if (hlen <= 0 || hlen >= host_sz) {
        return 0;
    }
    memcpy(host, p, (size_t)hlen);
    host[hlen] = '\0';
    return 1;
}

static int send_report_via_nss(const char *endpoint, const char *body, int body_len,
                               char *status_out, int status_sz)
{
    int is_https = 1;
    char host[160];
    unsigned short port = 443;
    char path[160];
    HMODULE hNspr = NULL;
    HMODULE hNss = NULL;
    HMODULE hSsl = NULL;
    PR_InitFn pPR_Init;
    PR_OpenTCPSocketFn pPR_OpenTCPSocket;
    PR_GetHostByNameFn pPR_GetHostByName;
    PR_EnumerateHostEntFn pPR_EnumerateHostEnt;
    PR_ConnectFn pPR_Connect;
    PR_WriteFn pPR_Write;
    PR_ReadFn pPR_Read;
    PR_CloseFn pPR_Close;
    PR_MillisecondsToIntervalFn pPR_MsToInterval;
    PR_GetErrorFn pPR_GetError;
    NSS_NoDB_InitFn pNSS_NoDB_Init = NULL;
    NSS_ShutdownFn pNSS_Shutdown = NULL;
    SECMOD_LoadUserModuleFn pSECMOD_LoadUserModule = NULL;
    NSS_SetDomesticPolicyFn pNSS_SetDomesticPolicy = NULL;
    SSL_ImportFDFn pSSL_ImportFD = NULL;
    SSL_OptionSetFn pSSL_OptionSet = NULL;
    SSL_SetURLFn pSSL_SetURL = NULL;
    SSL_ResetHandshakeFn pSSL_ResetHandshake = NULL;
    SSL_ForceHandshakeFn pSSL_ForceHandshake = NULL;
    PRFileDescPtr fd = NULL;
    PRFileDescPtr ssl_fd = NULL;
    char hostbuf[4096];
    RZ_PRHostEnt he;
    RZ_PRNetAddr addr;
    PRUint32 timeout;
    char req_hdr[768];
    int hdr_len;
    char resp[1024];
    int rlen;
    int ok = 0;
    int nss_inited = 0;
    char dll_path[MAX_PATH];

    if (!parse_url(endpoint, &is_https, host, sizeof(host), &port, path, sizeof(path))) {
        _snprintf(status_out, status_sz - 1, "Invalid endpoint URL.");
        status_out[status_sz - 1] = '\0';
        return 0;
    }

    if (g_exe_dir[0]) {
        SetCurrentDirectoryA(g_exe_dir);
    }

    hNspr = LoadLibraryA("nspr4.dll");
    if (!hNspr) {
        _snprintf(status_out, status_sz - 1, "Could not load nspr4.dll.");
        status_out[status_sz - 1] = '\0';
        return 0;
    }

    pPR_Init             = (PR_InitFn)GetProcAddress(hNspr, "PR_Init");
    pPR_OpenTCPSocket    = (PR_OpenTCPSocketFn)GetProcAddress(hNspr, "PR_OpenTCPSocket");
    pPR_GetHostByName    = (PR_GetHostByNameFn)GetProcAddress(hNspr, "PR_GetHostByName");
    pPR_EnumerateHostEnt = (PR_EnumerateHostEntFn)GetProcAddress(hNspr, "PR_EnumerateHostEnt");
    pPR_Connect          = (PR_ConnectFn)GetProcAddress(hNspr, "PR_Connect");
    pPR_Write            = (PR_WriteFn)GetProcAddress(hNspr, "PR_Write");
    pPR_Read             = (PR_ReadFn)GetProcAddress(hNspr, "PR_Read");
    pPR_Close            = (PR_CloseFn)GetProcAddress(hNspr, "PR_Close");
    pPR_MsToInterval     = (PR_MillisecondsToIntervalFn)GetProcAddress(hNspr, "PR_MillisecondsToInterval");
    pPR_GetError         = (PR_GetErrorFn)GetProcAddress(hNspr, "PR_GetError");

    if (!pPR_Init || !pPR_OpenTCPSocket || !pPR_GetHostByName || !pPR_EnumerateHostEnt ||
        !pPR_Connect || !pPR_Write || !pPR_Read || !pPR_Close || !pPR_MsToInterval) {
        _snprintf(status_out, status_sz - 1, "Missing required NSPR exports.");
        status_out[status_sz - 1] = '\0';
        goto cleanup;
    }

    pPR_Init(RZ_PR_USER_THREAD, RZ_PR_PRIORITY_NORMAL, 0);

    if (is_https) {
        hNss = LoadLibraryA("nss3.dll");
        hSsl = LoadLibraryA("ssl3.dll");
        if (!hNss || !hSsl) {
            _snprintf(status_out, status_sz - 1, "Could not load nss3.dll / ssl3.dll.");
            status_out[status_sz - 1] = '\0';
            goto cleanup;
        }
        pNSS_NoDB_Init         = (NSS_NoDB_InitFn)GetProcAddress(hNss, "NSS_NoDB_Init");
        pNSS_Shutdown          = (NSS_ShutdownFn)GetProcAddress(hNss, "NSS_Shutdown");
        pSECMOD_LoadUserModule = (SECMOD_LoadUserModuleFn)GetProcAddress(hNss, "SECMOD_LoadUserModule");
        pNSS_SetDomesticPolicy = (NSS_SetDomesticPolicyFn)GetProcAddress(hSsl, "NSS_SetDomesticPolicy");
        pSSL_ImportFD          = (SSL_ImportFDFn)GetProcAddress(hSsl, "SSL_ImportFD");
        pSSL_OptionSet         = (SSL_OptionSetFn)GetProcAddress(hSsl, "SSL_OptionSet");
        pSSL_SetURL            = (SSL_SetURLFn)GetProcAddress(hSsl, "SSL_SetURL");
        pSSL_ResetHandshake    = (SSL_ResetHandshakeFn)GetProcAddress(hSsl, "SSL_ResetHandshake");
        pSSL_ForceHandshake    = (SSL_ForceHandshakeFn)GetProcAddress(hSsl, "SSL_ForceHandshake");

        if (!pNSS_NoDB_Init || !pSSL_ImportFD || !pSSL_OptionSet ||
            !pSSL_SetURL || !pSSL_ResetHandshake || !pSSL_ForceHandshake) {
            _snprintf(status_out, status_sz - 1, "Missing required NSS/SSL exports.");
            status_out[status_sz - 1] = '\0';
            goto cleanup;
        }
        if (pNSS_NoDB_Init(NULL) != 0) {
            _snprintf(status_out, status_sz - 1, "NSS initialization failed.");
            status_out[status_sz - 1] = '\0';
            goto cleanup;
        }
        nss_inited = 1;
        if (pNSS_SetDomesticPolicy) {
            pNSS_SetDomesticPolicy();
        }
        if (pSECMOD_LoadUserModule) {
            _snprintf(dll_path, sizeof(dll_path) - 1,
                      "name=\"Root Certs\" library=\"nssckbi.dll\"");
            dll_path[sizeof(dll_path) - 1] = '\0';
            pSECMOD_LoadUserModule(dll_path, NULL, 0);
        }
    }

    memset(&he, 0, sizeof(he));
    if (pPR_GetHostByName(host, hostbuf, sizeof(hostbuf), &he) != 0) {
        _snprintf(status_out, status_sz - 1, "DNS lookup failed for %s.", host);
        status_out[status_sz - 1] = '\0';
        goto cleanup;
    }

    memset(&addr, 0, sizeof(addr));
    if (pPR_EnumerateHostEnt(0, &he, port, &addr) <= 0) {
        _snprintf(status_out, status_sz - 1, "No IPv4 address for %s.", host);
        status_out[status_sz - 1] = '\0';
        goto cleanup;
    }

    fd = pPR_OpenTCPSocket(RZ_PR_AF_INET);
    if (!fd) {
        _snprintf(status_out, status_sz - 1, "Failed to open TCP socket.");
        status_out[status_sz - 1] = '\0';
        goto cleanup;
    }

    timeout = pPR_MsToInterval(10000);
    if (pPR_Connect(fd, &addr, timeout) != 0) {
        _snprintf(status_out, status_sz - 1, "Could not connect to %s:%u.", host, (unsigned int)port);
        status_out[status_sz - 1] = '\0';
        goto cleanup;
    }

    if (is_https) {
        ssl_fd = pSSL_ImportFD(NULL, fd);
        if (!ssl_fd) {
            _snprintf(status_out, status_sz - 1, "TLS setup failed (SSL_ImportFD).");
            status_out[status_sz - 1] = '\0';
            goto cleanup;
        }
        fd = ssl_fd;
        pSSL_OptionSet(fd, RZ_SSL_SECURITY, 1);
        pSSL_OptionSet(fd, RZ_SSL_HANDSHAKE_AS_CLIENT, 1);
        pSSL_OptionSet(fd, RZ_SSL_ENABLE_SSL2, 0);
        pSSL_OptionSet(fd, RZ_SSL_ENABLE_SSL3, 0);
        pSSL_OptionSet(fd, RZ_SSL_ENABLE_TLS, 1);
        pSSL_SetURL(fd, host);
        pSSL_ResetHandshake(fd, 0);
        if (pSSL_ForceHandshake(fd) != 0) {
            PRInt32 err = pPR_GetError ? pPR_GetError() : 0;
            _snprintf(status_out, status_sz - 1, "TLS handshake failed (err=%d).", (int)err);
            status_out[status_sz - 1] = '\0';
            goto cleanup;
        }
    }

    hdr_len = _snprintf(
        req_hdr, sizeof(req_hdr) - 1,
        "POST %s HTTP/1.1\r\n"
        "Host: %s\r\n"
        "User-Agent: RelictCrashReporter/0.1\r\n"
        "Content-Type: text/plain; charset=utf-8\r\n"
        "Content-Length: %d\r\n"
        "Connection: close\r\n\r\n",
        path, host, body_len);
    req_hdr[sizeof(req_hdr) - 1] = '\0';

    if (pPR_Write(fd, req_hdr, hdr_len) != hdr_len ||
        pPR_Write(fd, body, body_len) != body_len) {
        _snprintf(status_out, status_sz - 1, "Failed while sending crash report.");
        status_out[status_sz - 1] = '\0';
        goto cleanup;
    }

    memset(resp, 0, sizeof(resp));
    rlen = pPR_Read(fd, resp, sizeof(resp) - 1);
    if (rlen > 0 && (strstr(resp, " 200 ") != NULL || strstr(resp, " 201 ") != NULL)) {
        const char *rid = strstr(resp, "\"report_id\"");
        if (rid) {
            const char *q1 = strchr(rid + 11, '"');
            const char *q2 = q1 ? strchr(q1 + 1, '"') : NULL;
            if (q1 && q2 && (q2 - q1 - 1) > 0 && (q2 - q1 - 1) < 32) {
                char idbuf[32];
                int idlen = (int)(q2 - q1 - 1);
                memcpy(idbuf, q1 + 1, (size_t)idlen);
                idbuf[idlen] = '\0';
                _snprintf(status_out, status_sz - 1,
                          "Report sent! Reference ID: %s. Thank you.", idbuf);
                status_out[status_sz - 1] = '\0';
                ok = 1;
                goto cleanup;
            }
        }
        _snprintf(status_out, status_sz - 1, "Report sent! Thank you.");
        status_out[status_sz - 1] = '\0';
        ok = 1;
    } else {
        _snprintf(status_out, status_sz - 1, "Server rejected or timed out.");
        status_out[status_sz - 1] = '\0';
    }

cleanup:
    if (fd && pPR_Close) {
        pPR_Close(fd);
    }
    if (nss_inited && pNSS_Shutdown) {
        pNSS_Shutdown();
    }
    if (hSsl) {
        FreeLibrary(hSsl);
    }
    if (hNss) {
        FreeLibrary(hNss);
    }
    if (hNspr) {
        FreeLibrary(hNspr);
    }
    return ok;
}

static void do_send_action(void)
{
    char status[256];
    int ok;

    if (g_hwnd_send) {
        EnableWindow(g_hwnd_send, FALSE);
    }
    if (g_hwnd_status) {
        SetWindowTextA(g_hwnd_status, "Sending crash report...");
        UpdateWindow(g_hwnd_status);
    }

    ok = send_report_via_nss(g_endpoint, g_report_buf, g_report_len, status, sizeof(status));
    g_sent_ok = ok;

    if (g_hwnd_status) {
        SetWindowTextA(g_hwnd_status, status);
    }
    if (ok) {
        if (g_hwnd_close) {
            SetWindowTextA(g_hwnd_close, "Close");
        }
    } else {
        if (g_hwnd_send) {
            EnableWindow(g_hwnd_send, TRUE);
        }
    }
}

static LRESULT CALLBACK crash_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_CREATE:
        {
            HFONT hGuiFont = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
            HFONT hMonoFont = (HFONT)GetStockObject(ANSI_FIXED_FONT);
            char intro[512];
            HWND hLbl;
            HWND hEdit;

            _snprintf(
                intro, sizeof(intro) - 1,
                "Relict encountered an unexpected problem and had to close.\r\n"
                "Clicking \"Send Crash Report\" will submit the diagnostic report below to:\r\n"
                "%s\r\n"
                "No browsing history, cookies, or personal files are included.",
                g_endpoint);
            intro[sizeof(intro) - 1] = '\0';

            hLbl = CreateWindowA("STATIC", intro,
                                 WS_CHILD | WS_VISIBLE | SS_LEFT,
                                 12, 10, 490, 68, hwnd, NULL, NULL, NULL);
            SendMessageA(hLbl, WM_SETFONT, (WPARAM)hGuiFont, TRUE);

            hEdit = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", g_report_buf,
                                    WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL |
                                    ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | ES_AUTOHSCROLL,
                                    12, 84, 490, 200, hwnd, (HMENU)IDC_EDIT_REPORT, NULL, NULL);
            SendMessageA(hEdit, WM_SETFONT, (WPARAM)hMonoFont, TRUE);

            g_hwnd_status = CreateWindowA("STATIC", "Ready. Review the report above before sending.",
                                          WS_CHILD | WS_VISIBLE | SS_LEFT,
                                          12, 292, 490, 20, hwnd, (HMENU)IDC_LBL_STATUS, NULL, NULL);
            SendMessageA(g_hwnd_status, WM_SETFONT, (WPARAM)hGuiFont, TRUE);

            g_hwnd_send = CreateWindowA("BUTTON", "Send Crash Report",
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                                        230, 318, 150, 28, hwnd, (HMENU)IDC_BTN_SEND, NULL, NULL);
            SendMessageA(g_hwnd_send, WM_SETFONT, (WPARAM)hGuiFont, TRUE);

            g_hwnd_close = CreateWindowA("BUTTON", "Don't Send",
                                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                         390, 318, 112, 28, hwnd, (HMENU)IDC_BTN_CLOSE, NULL, NULL);
            SendMessageA(g_hwnd_close, WM_SETFONT, (WPARAM)hGuiFont, TRUE);
        }
        return 0;

    case WM_COMMAND:
        if (LOWORD(wParam) == IDC_BTN_SEND) {
            do_send_action();
            return 0;
        }
        if (LOWORD(wParam) == IDC_BTN_CLOSE) {
            DestroyWindow(hwnd);
            return 0;
        }
        break;

    case WM_DESTROY:
        PostQuitMessage(g_sent_ok ? 0 : 1);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static int load_report_file(const char *path)
{
    FILE *fp = fopen(path, "rb");
    size_t n;
    if (!fp) {
        return 0;
    }
    n = fread(g_report_buf, 1, MAX_REPORT_BYTES, fp);
    fclose(fp);
    g_report_buf[n] = '\0';
    g_report_len = (int)n;
    return (n > 0);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmdLine, int nShow)
{
    int argc = __argc;
    char **argv = __argv;
    const char *report_path = NULL;
    char exe_path[MAX_PATH];
    char *slash;
    int i;
    WNDCLASSA wc;
    MSG msg;
    int sw, sh, wx, wy;

    (void)hPrev;
    (void)lpCmdLine;

    if (GetModuleFileNameA(NULL, exe_path, sizeof(exe_path)) > 0) {
        slash = strrchr(exe_path, '\\');
        if (slash) {
            *slash = '\0';
            strncpy(g_exe_dir, exe_path, sizeof(g_exe_dir) - 1);
            g_exe_dir[sizeof(g_exe_dir) - 1] = '\0';
        }
    }

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--auto-send") == 0) {
            g_auto_send = 1;
        } else if (strcmp(argv[i], "--endpoint") == 0 && (i + 1) < argc) {
            strncpy(g_endpoint, argv[++i], sizeof(g_endpoint) - 1);
            g_endpoint[sizeof(g_endpoint) - 1] = '\0';
        } else if (!report_path) {
            report_path = argv[i];
        }
    }

    if (!report_path || !load_report_file(report_path)) {
        _snprintf(g_report_buf, sizeof(g_report_buf) - 1,
                  "AppName: retrozilla.exe\r\nError: crash report file missing.\r\n");
        g_report_len = (int)strlen(g_report_buf);
    }

    if (g_auto_send) {
        char st[256];
        int ok = send_report_via_nss(g_endpoint, g_report_buf, g_report_len, st, sizeof(st));
        return ok ? 0 : 1;
    }

    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = crash_wnd_proc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = "RelictCrashReporterWnd";
    RegisterClassA(&wc);

    sw = GetSystemMetrics(SM_CXSCREEN);
    sh = GetSystemMetrics(SM_CYSCREEN);
    wx = (sw > 524) ? ((sw - 524) / 2) : 10;
    wy = (sh > 384) ? ((sh - 384) / 2) : 10;

    g_hwnd_main = CreateWindowA(
        "RelictCrashReporterWnd", "Relict Crash Reporter",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        wx, wy, 524, 384, NULL, NULL, hInst, NULL);
    if (!g_hwnd_main) {
        return 1;
    }

    ShowWindow(g_hwnd_main, nShow ? nShow : SW_SHOWNORMAL);
    UpdateWindow(g_hwnd_main);

    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return (int)msg.wParam;
}
