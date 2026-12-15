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
 * The Original Code is RetroZilla progressive OS confinement.
 *
 * Contributor(s):
 *   RetroZilla Contributors
 *
 * Alternatively, the contents of this file may be used under the terms of
 * either the GNU General Public License Version 2 or later (the "GPL"), or
 * the GNU Lesser General Public License Version 2.1 or later (the "LGPL"),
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

#include "nsRZConfinement.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__linux__) && !defined(XP_LINUX)
#define XP_LINUX 1
#endif

#include "nsStringSupport.h"
#include "nsCOMPtr.h"
#include "nsServiceManagerUtils.h"
#include "nsIPrefService.h"
#include "nsIPrefBranch.h"
#include "nsIFile.h"
#include "nsDirectoryServiceUtils.h"
#include "nsAppDirectoryServiceDefs.h"
#include "nsDirectoryServiceDefs.h"
#include "nsRZOsCaps.h"

#ifdef XP_WIN
#include <windows.h>

#define RZ_PROCESS_DEP_ENABLE                   0x00000001
#define RZ_HEAP_ENABLE_TERMINATION_ON_CORRUPTION 1
#endif /* XP_WIN */

#ifdef XP_LINUX
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <limits.h>
#include <linux/seccomp.h>
#include <linux/filter.h>
#include <linux/audit.h>

#ifndef PR_SET_NO_NEW_PRIVS
#define PR_SET_NO_NEW_PRIVS 38
#endif

#ifndef O_PATH
#define O_PATH 010000000
#endif

#ifndef O_CLOEXEC
#define O_CLOEXEC 02000000
#endif

/* Landlock ABI v1+ constants and structs defined locally so compilation
 * succeeds on Linux headers older than 5.13. */
#ifndef __NR_landlock_create_ruleset
#define __NR_landlock_create_ruleset 444
#endif
#ifndef __NR_landlock_add_rule
#define __NR_landlock_add_rule 445
#endif
#ifndef __NR_landlock_restrict_self
#define __NR_landlock_restrict_self 446
#endif

#define RZ_LANDLOCK_CREATE_RULESET_VERSION (1u << 0)
#define RZ_LANDLOCK_RULE_PATH_BENEATH        1

#define RZ_LANDLOCK_ACCESS_FS_EXECUTE     (1ULL << 0)
#define RZ_LANDLOCK_ACCESS_FS_WRITE_FILE  (1ULL << 1)
#define RZ_LANDLOCK_ACCESS_FS_READ_FILE   (1ULL << 2)
#define RZ_LANDLOCK_ACCESS_FS_READ_DIR    (1ULL << 3)
#define RZ_LANDLOCK_ACCESS_FS_REMOVE_DIR  (1ULL << 4)
#define RZ_LANDLOCK_ACCESS_FS_REMOVE_FILE (1ULL << 5)
#define RZ_LANDLOCK_ACCESS_FS_MAKE_CHAR   (1ULL << 6)
#define RZ_LANDLOCK_ACCESS_FS_MAKE_DIR    (1ULL << 7)
#define RZ_LANDLOCK_ACCESS_FS_MAKE_REG    (1ULL << 8)
#define RZ_LANDLOCK_ACCESS_FS_MAKE_SOCK   (1ULL << 9)
#define RZ_LANDLOCK_ACCESS_FS_MAKE_FIFO   (1ULL << 10)
#define RZ_LANDLOCK_ACCESS_FS_MAKE_BLOCK  (1ULL << 11)
#define RZ_LANDLOCK_ACCESS_FS_MAKE_SYM    (1ULL << 12)

#define RZ_LANDLOCK_ACCESS_FS_ALL_V1 ((1ULL << 13) - 1ULL)

#define RZ_LANDLOCK_ACCESS_RO \
  (RZ_LANDLOCK_ACCESS_FS_EXECUTE | \
   RZ_LANDLOCK_ACCESS_FS_READ_FILE | \
   RZ_LANDLOCK_ACCESS_FS_READ_DIR)

#define RZ_LANDLOCK_ACCESS_RW \
  (RZ_LANDLOCK_ACCESS_RO | \
   RZ_LANDLOCK_ACCESS_FS_WRITE_FILE | \
   RZ_LANDLOCK_ACCESS_FS_REMOVE_DIR | \
   RZ_LANDLOCK_ACCESS_FS_REMOVE_FILE | \
   RZ_LANDLOCK_ACCESS_FS_MAKE_DIR | \
   RZ_LANDLOCK_ACCESS_FS_MAKE_REG | \
   RZ_LANDLOCK_ACCESS_FS_MAKE_SYM)

struct rz_landlock_ruleset_attr {
  PRUint64 handled_access_fs;
};

struct rz_landlock_path_beneath_attr {
  PRUint64 allowed_access;
  PRInt32  parent_fd;
} __attribute__((packed));

/* Seccomp fallback constants for older Linux headers */
#ifndef SECCOMP_MODE_FILTER
#define SECCOMP_MODE_FILTER 2
#endif
#ifndef SECCOMP_RET_KILL_PROCESS
#define SECCOMP_RET_KILL_PROCESS 0x80000000U
#endif
#ifndef SECCOMP_RET_ALLOW
#define SECCOMP_RET_ALLOW 0x7fff0000U
#endif
#ifndef SECCOMP_RET_ERRNO
#define SECCOMP_RET_ERRNO 0x00050000U
#endif
#ifndef SECCOMP_RET_DATA
#define SECCOMP_RET_DATA 0x0000ffffU
#endif
#ifndef __X32_SYSCALL_BIT
#define __X32_SYSCALL_BIT 0x40000000U
#endif

#ifndef __NR_bpf
#if defined(__x86_64__)
#define __NR_bpf 321
#elif defined(__i386__)
#define __NR_bpf 357
#elif defined(__aarch64__)
#define __NR_bpf 280
#endif
#endif

#ifndef __NR_userfaultfd
#if defined(__x86_64__)
#define __NR_userfaultfd 323
#elif defined(__i386__)
#define __NR_userfaultfd 374
#elif defined(__aarch64__)
#define __NR_userfaultfd 282
#endif
#endif
#endif /* XP_LINUX */

static PRBool
RZ_IsConfinementLogEnabled(void)
{
  const char *val = getenv("RZ_CONFINEMENT_LOG");
  return (val && val[0] == '1' && val[1] == '\0') ? PR_TRUE : PR_FALSE;
}

static void
RZ_ConfinementLog(const char *aMsg)
{
  if (RZ_IsConfinementLogEnabled()) {
    fprintf(stderr, "[rz-confinement] %s\n", aMsg);
  }
}

static PRBool
RZ_IsConfinementDisabled(int aArgc, char **aArgv)
{
  const char *envVal = getenv("RZ_DISABLE_CONFINEMENT");
  if (envVal && envVal[0] == '1' && envVal[1] == '\0') {
    return PR_TRUE;
  }
  if (aArgv) {
    int i;
    for (i = 1; i < aArgc; ++i) {
      if (aArgv[i] &&
          (strcmp(aArgv[i], "--no-sandbox") == 0 ||
           strcmp(aArgv[i], "-no-sandbox") == 0)) {
        return PR_TRUE;
      }
    }
  }
  return PR_FALSE;
}

#ifdef XP_WIN
static void
RZ_ApplyWin32DllDirectory(const RZOsCaps *aCaps, const RZOsProcTable *aProcs)
{
  if (aCaps->os_tier >= RZ_OS_TIER_WINXP && aProcs->pSetDllDirectoryA) {
    if (aProcs->pSetDllDirectoryA("")) {
      RZ_SetWin32DllDirHardened(PR_TRUE);
      RZ_ConfinementLog("win32: SetDllDirectoryA(\"\") enabled");
    } else {
      RZ_ConfinementLog("win32: SetDllDirectoryA(\"\") failed");
    }
  }
}

/*
 * Win32 progressive confinement entry point.
 *
 * Pref "security.sandbox.win32.level" (integer, default 1):
 *   0: off (no Win32 process mitigations applied).
 *   1: process mitigations (SetDllDirectoryA(""), SetProcessDEPPolicy, and
 *      HeapSetInformation terminate-on-corruption), dynamically resolved via
 *      RZ_GetOsProcTable() and gated by RZ_GetOsCaps() so Win95/98/ME/NT4
 *      (api_flags == 0) make zero post-Win95 API calls.
 *   2+: not implemented; logs a notice under RZ_CONFINEMENT_LOG=1 and falls
 *      back to level 1 mitigations only.
 */
static void
RZ_ApplyWin32Confinement(PRInt32 aLevel)
{
  const RZOsCaps *caps = RZ_GetOsCaps();
  const RZOsProcTable *procs = RZ_GetOsProcTable();

  if (!caps || !procs) {
    return;
  }

  /* On Win95/98/ME/NT4/2000, api_flags and XP+ proc pointers are 0. */
  if (aLevel <= 0) {
    RZ_ConfinementLog("win32: disabled by security.sandbox.win32.level=0");
    return;
  }

  RZ_ApplyWin32DllDirectory(caps, procs);

  if ((caps->api_flags & RZ_OS_API_DEP_POLICY) && procs->pSetProcessDEPPolicy) {
    if (procs->pSetProcessDEPPolicy(RZ_PROCESS_DEP_ENABLE)) {
      RZ_ConfinementLog("win32: SetProcessDEPPolicy(PROCESS_DEP_ENABLE) enabled");
    } else {
      RZ_ConfinementLog("win32: SetProcessDEPPolicy failed");
    }
  }

  if ((caps->api_flags & RZ_OS_API_HEAP_CORRUPT_TERM) && procs->pHeapSetInformation) {
    if (procs->pHeapSetInformation(NULL,
                                   RZ_HEAP_ENABLE_TERMINATION_ON_CORRUPTION,
                                   NULL,
                                   0)) {
      RZ_ConfinementLog("win32: HeapSetInformation(TerminateOnCorruption) enabled");
    } else {
      RZ_ConfinementLog("win32: HeapSetInformation failed");
    }
  }

  if (aLevel >= 2) {
    RZ_ConfinementLog("win32: security.sandbox.win32.level >= 2 is not implemented; applying level 1 mitigations only");
  }
}
#endif /* XP_WIN */

#ifdef XP_LINUX
static PRBool
RZ_LandlockAddPath(int aRulesetFd, const char *aPath, PRUint64 aAccess)
{
  int fd;
  struct rz_landlock_path_beneath_attr pathAttr;
  long rc;

  if (!aPath || !aPath[0]) {
    return PR_FALSE;
  }

  fd = open(aPath, O_PATH | O_CLOEXEC);
  if (fd < 0) {
    return PR_FALSE;
  }

  pathAttr.allowed_access = aAccess;
  pathAttr.parent_fd = (PRInt32)fd;

  rc = syscall(__NR_landlock_add_rule,
               aRulesetFd,
               RZ_LANDLOCK_RULE_PATH_BENEATH,
               &pathAttr,
               0);
  close(fd);
  return (rc == 0) ? PR_TRUE : PR_FALSE;
}

static PRBool
RZ_GetSpecialDirNativePath(const char *aProp, nsCAutoString &aOut)
{
  nsCOMPtr<nsIFile> dir;
  nsresult rv = NS_GetSpecialDirectory(aProp, getter_AddRefs(dir));
  if (NS_FAILED(rv) || !dir) {
    return PR_FALSE;
  }
  rv = dir->GetNativePath(aOut);
  return NS_SUCCEEDED(rv) && !aOut.IsEmpty();
}

static void
RZ_LandlockAddDirOfFileUrl(int aRulesetFd, const char *aArg)
{
  const char *pathStart;
  const char *lastSlash;
  size_t dirLen;
  nsCAutoString dirPath;

  if (!aArg || strncmp(aArg, "file://", 7) != 0) {
    return;
  }
  pathStart = aArg + 7;
  if (pathStart[0] != '/') {
    return;
  }
  lastSlash = strrchr(pathStart, '/');
  if (!lastSlash || lastSlash == pathStart) {
    return;
  }
  dirLen = (size_t)(lastSlash - pathStart);
  dirPath.Assign(pathStart, (PRUint32)dirLen);
  RZ_LandlockAddPath(aRulesetFd, dirPath.get(), RZ_LANDLOCK_ACCESS_RO);
}

static void
RZ_LandlockAddBuildTreeRoots(int aRulesetFd, const char *aBinPath)
{
  size_t len;
  const char *p;
  nsCAutoString cleanBin(aBinPath);
  nsCAutoString objRoot;
  nsCAutoString srcRoot;
  PRInt32 slashPos;
  char resolved[PATH_MAX];
  nsCAutoString probe;

  while (cleanBin.Length() > 1 && cleanBin.Last() == '/') {
    cleanBin.Truncate(cleanBin.Length() - 1);
  }
  len = cleanBin.Length();
  if (len > 9 && strcmp(cleanBin.get() + len - 9, "/dist/bin") == 0) {
    /* Uninstalled build tree: dist/bin symlinks into obj-* and topsrcdir. */
    objRoot.Assign(cleanBin.get(), (PRUint32)(len - 9));
    RZ_LandlockAddPath(aRulesetFd, objRoot.get(), RZ_LANDLOCK_ACCESS_RO);

    p = objRoot.get();
    slashPos = objRoot.RFindChar('/');
    if (slashPos > 0) {
      srcRoot.Assign(p, (PRUint32)slashPos);
      RZ_LandlockAddPath(aRulesetFd, srcRoot.get(), RZ_LANDLOCK_ACCESS_RO);
    }
  }

  /* Also handle symlinked bin dirs (e.g. RZ_BIN_DIR) by resolving ua.css. */
  probe.Assign(cleanBin);
  probe.Append("/res/ua.css");
  if (realpath(probe.get(), resolved)) {
    const char *suffix = "/layout/style/ua.css";
    size_t rlen = strlen(resolved);
    size_t slen = strlen(suffix);
    if (rlen > slen && strcmp(resolved + rlen - slen, suffix) == 0) {
      nsCAutoString repoRoot;
      repoRoot.Assign(resolved, (PRUint32)(rlen - slen));
      RZ_LandlockAddPath(aRulesetFd, repoRoot.get(), RZ_LANDLOCK_ACCESS_RO);
    }
  }
}

static void
RZ_ApplyLinuxLandlock(const RZOsCaps *aCaps,
                      nsIPrefBranch *aPrefs,
                      int aArgc,
                      char **aArgv)
{
  long abi;
  struct rz_landlock_ruleset_attr rulesetAttr;
  int rulesetFd;
  nsCAutoString profPath;
  nsCAutoString binPath;
  nsXPIDLCString dlPref;
  const char *tmpDir;
  const char *homeDir;

  if (!(aCaps->api_flags & RZ_OS_API_LINUX_LANDLOCK)) {
    RZ_ConfinementLog("linux: Landlock not supported by kernel");
    return;
  }

  abi = syscall(__NR_landlock_create_ruleset,
                (void *)0,
                0,
                RZ_LANDLOCK_CREATE_RULESET_VERSION);
  if (abi < 1) {
    RZ_ConfinementLog("linux: Landlock ABI < 1");
    return;
  }

  rulesetAttr.handled_access_fs = RZ_LANDLOCK_ACCESS_FS_ALL_V1;
  rulesetFd = (int)syscall(__NR_landlock_create_ruleset,
                           &rulesetAttr,
                           sizeof(rulesetAttr),
                           0);
  if (rulesetFd < 0) {
    RZ_ConfinementLog("linux: landlock_create_ruleset failed");
    return;
  }

  /* Read-write paths: profile dir, $HOME/.mozilla, $HOME/.retrozilla,
   * downloads dir, /tmp, and /dev (null/urandom/shm/dri). */
  if (RZ_GetSpecialDirNativePath(NS_APP_USER_PROFILE_50_DIR, profPath)) {
    RZ_LandlockAddPath(rulesetFd, profPath.get(), RZ_LANDLOCK_ACCESS_RW);
  }
  if (aPrefs &&
      NS_SUCCEEDED(aPrefs->GetCharPref("browser.download.dir",
                                       getter_Copies(dlPref))) &&
      dlPref && dlPref[0]) {
    RZ_LandlockAddPath(rulesetFd, dlPref.get(), RZ_LANDLOCK_ACCESS_RW);
  }
  homeDir = getenv("HOME");
  if (homeDir && homeDir[0]) {
    nsCAutoString mozillaDir(homeDir);
    nsCAutoString rzDir(homeDir);
    nsCAutoString dlFallback(homeDir);
    mozillaDir.Append("/.mozilla");
    rzDir.Append("/.retrozilla");
    dlFallback.Append("/Downloads");
    RZ_LandlockAddPath(rulesetFd, mozillaDir.get(), RZ_LANDLOCK_ACCESS_RW);
    RZ_LandlockAddPath(rulesetFd, rzDir.get(), RZ_LANDLOCK_ACCESS_RW);
    RZ_LandlockAddPath(rulesetFd, dlFallback.get(), RZ_LANDLOCK_ACCESS_RW);
  }
  RZ_LandlockAddPath(rulesetFd, "/tmp", RZ_LANDLOCK_ACCESS_RW);
  tmpDir = getenv("TMPDIR");
  if (tmpDir && tmpDir[0] && strcmp(tmpDir, "/tmp") != 0) {
    RZ_LandlockAddPath(rulesetFd, tmpDir, RZ_LANDLOCK_ACCESS_RW);
  }
  RZ_LandlockAddPath(rulesetFd, "/dev", RZ_LANDLOCK_ACCESS_RW);

  /* Read-only system and application binary paths */
  {
    static const char * const kReadOnlyPaths[] = {
      "/usr",
      "/lib",
      "/lib64",
      "/lib32",
      "/etc",
      "/proc",
      "/run",
      "/var/cache/fontconfig",
      "/var/lib/dbus"
    };
    size_t idx;
    for (idx = 0; idx < sizeof(kReadOnlyPaths) / sizeof(kReadOnlyPaths[0]); ++idx) {
      RZ_LandlockAddPath(rulesetFd, kReadOnlyPaths[idx], RZ_LANDLOCK_ACCESS_RO);
    }
  }
  if (RZ_GetSpecialDirNativePath(NS_XPCOM_CURRENT_PROCESS_DIR, binPath)) {
    RZ_LandlockAddPath(rulesetFd, binPath.get(), RZ_LANDLOCK_ACCESS_RO);
    RZ_LandlockAddBuildTreeRoots(rulesetFd, binPath.get());
  }
  if (aArgv) {
    int i;
    for (i = 1; i < aArgc; ++i) {
      RZ_LandlockAddDirOfFileUrl(rulesetFd, aArgv[i]);
    }
  }

  if (syscall(__NR_landlock_restrict_self, rulesetFd, 0) == 0) {
    if (RZ_IsConfinementLogEnabled()) {
      fprintf(stderr,
              "[rz-confinement] linux: Landlock ABI v%ld enforced\n",
              abi);
    }
  } else {
    RZ_ConfinementLog("linux: landlock_restrict_self failed");
  }

  close(rulesetFd);
}

static void
RZ_ApplyLinuxSeccomp(const RZOsCaps *aCaps)
{
#if defined(__x86_64__)
  const PRUint32 expectedArch = AUDIT_ARCH_X86_64;
#elif defined(__i386__)
  const PRUint32 expectedArch = AUDIT_ARCH_I386;
#elif defined(__aarch64__)
  const PRUint32 expectedArch = AUDIT_ARCH_AARCH64;
#else
  const PRUint32 expectedArch = 0;
#endif

  if (!(aCaps->api_flags & RZ_OS_API_LINUX_SECCOMP)) {
    RZ_ConfinementLog("linux: seccomp not supported by kernel");
    return;
  }

  if (expectedArch == 0) {
    RZ_ConfinementLog("linux: seccomp unsupported architecture");
    return;
  }

  {
    struct sock_filter filter[] = {
      /* Load arch and fail closed on ABI mismatch (e.g. i386 int 0x80 on
       * x86_64). SECCOMP_RET_KILL_PROCESS (Linux 4.14+; kernels 3.5-4.13
       * treat unknown return actions as SECCOMP_RET_KILL_THREAD) prevents
       * alternate-ABI syscalls from bypassing the deny-list below. */
      BPF_STMT(BPF_LD | BPF_W | BPF_ABS, (PRUint32)offsetof(struct seccomp_data, arch)),
      BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, expectedArch, 1, 0),
      BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),

      /* Load syscall number */
      BPF_STMT(BPF_LD | BPF_W | BPF_ABS, (PRUint32)offsetof(struct seccomp_data, nr)),

#if defined(__x86_64__)
      /* Deny x32 ABI syscalls (nr with __X32_SYSCALL_BIT set) with EPERM
       * before checking native x86_64 syscall numbers so they cannot bypass
       * the deny-list. */
      BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, (PRUint32)__X32_SYSCALL_BIT, 7, 0),
#endif

      /* Deny high-risk syscalls with EPERM */
      BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_ptrace, 6, 0),
      BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_kexec_load, 5, 0),
      BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_mount, 4, 0),
#ifdef __NR_bpf
      BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_bpf, 3, 0),
#else
      BPF_STMT(BPF_LD | BPF_W | BPF_ABS, (PRUint32)offsetof(struct seccomp_data, nr)),
#endif
#ifdef __NR_userfaultfd
      BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_userfaultfd, 2, 0),
#else
      BPF_STMT(BPF_LD | BPF_W | BPF_ABS, (PRUint32)offsetof(struct seccomp_data, nr)),
#endif
      BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_init_module, 1, 0),

      /* Allow everything else */
      BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),

      /* Return EPERM */
      BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | (EPERM & SECCOMP_RET_DATA))
    };
    struct sock_fprog prog;
    prog.len = (unsigned short)(sizeof(filter) / sizeof(filter[0]));
    prog.filter = filter;

    if (prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &prog) == 0) {
      RZ_ConfinementLog("linux: seccomp-bpf deny-list enabled");
    } else {
      RZ_ConfinementLog("linux: PR_SET_SECCOMP failed");
    }
  }
}

/*
 * Linux progressive confinement entry point.
 *
 * Landlock filesystem confinement is opt-in via the boolean pref
 * "security.sandbox.linux.landlock" (default false) and seccomp-bpf
 * deny-listing is opt-in via "security.sandbox.linux.seccomp" (default false).
 * When Landlock is enabled, its allow-list covers only the active profile,
 * ~/.mozilla, ~/.retrozilla, ~/Downloads, browser.download.dir, /tmp, $TMPDIR,
 * /dev, and read-only system/binary directories; it does not cover other paths
 * under $HOME (such as ~/Documents, ~/Pictures, ~/.config, or ~/.fonts), and
 * both PR_SET_NO_NEW_PRIVS and the Landlock domain are inherited by spawned
 * external helper applications. PR_SET_NO_NEW_PRIVS is therefore only set when
 * Landlock or seccomp is actually going to be applied.
 */
static void
RZ_ApplyLinuxConfinement(nsIPrefBranch *aPrefs, int aArgc, char **aArgv)
{
  const RZOsCaps *caps = RZ_GetOsCaps();
  PRBool useLandlock = PR_FALSE;
  PRBool useSeccomp = PR_FALSE;
  PRBool needNoNewPrivs = PR_FALSE;

  if (!caps) {
    return;
  }

  if (aPrefs) {
    PRBool val = PR_FALSE;
    if (NS_SUCCEEDED(aPrefs->GetBoolPref("security.sandbox.linux.landlock", &val))) {
      useLandlock = val;
    }
    val = PR_FALSE;
    if (NS_SUCCEEDED(aPrefs->GetBoolPref("security.sandbox.linux.seccomp", &val))) {
      useSeccomp = val;
    }
  }

  if ((useLandlock && (caps->api_flags & RZ_OS_API_LINUX_LANDLOCK)) ||
      (useSeccomp && (caps->api_flags & RZ_OS_API_LINUX_SECCOMP))) {
    needNoNewPrivs = PR_TRUE;
  }

  if (needNoNewPrivs) {
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) == 0) {
      RZ_ConfinementLog("linux: PR_SET_NO_NEW_PRIVS enabled");
    } else {
      RZ_ConfinementLog("linux: PR_SET_NO_NEW_PRIVS failed");
    }
  } else {
    RZ_ConfinementLog("linux: PR_SET_NO_NEW_PRIVS skipped");
  }

  if (useLandlock) {
    RZ_ApplyLinuxLandlock(caps, aPrefs, aArgc, aArgv);
  } else {
    RZ_ConfinementLog("linux: Landlock disabled by pref");
  }

  if (useSeccomp) {
    RZ_ApplyLinuxSeccomp(caps);
  }
}
#endif /* XP_LINUX */

void
RZ_InitEarlyConfinement(int aArgc, char **aArgv)
{
  if (RZ_IsConfinementDisabled(aArgc, aArgv)) {
    RZ_ConfinementLog("early confinement disabled via --no-sandbox / RZ_DISABLE_CONFINEMENT");
    return;
  }

#ifdef XP_WIN
  {
    const RZOsCaps *caps = RZ_GetOsCaps();
    const RZOsProcTable *procs = RZ_GetOsProcTable();
    if (caps && procs) {
      RZ_ApplyWin32DllDirectory(caps, procs);
    }
  }
#endif
}

void
RZ_ApplyConfinement(int aArgc, char **aArgv)
{
  if (RZ_IsConfinementDisabled(aArgc, aArgv)) {
    RZ_ConfinementLog("confinement disabled via --no-sandbox / RZ_DISABLE_CONFINEMENT");
    return;
  }

  nsCOMPtr<nsIPrefBranch> prefs(do_GetService(NS_PREFSERVICE_CONTRACTID));

#ifdef XP_WIN
  {
    PRInt32 level = 1;
    if (prefs) {
      PRInt32 prefLevel = 1;
      if (NS_SUCCEEDED(prefs->GetIntPref("security.sandbox.win32.level", &prefLevel))) {
        level = prefLevel;
      }
    }
    RZ_ApplyWin32Confinement(level);
  }
#endif

#ifdef XP_LINUX
  RZ_ApplyLinuxConfinement(prefs, aArgc, aArgv);
#endif
}
