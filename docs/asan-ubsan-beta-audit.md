# RetroZilla Linux ASan + UBSan Beta Audit

## Configuration

- Mozconfig: `mozconfig-linux-asan.txt` (`-fsanitize=address,undefined -fno-omit-frame-pointer -O1 -g -fno-sanitize-recover=undefined -DMOZ_POISON_ARENA`)
- Runtime options:
  - `ASAN_OPTIONS="detect_leaks=0:detect_stack_use_after_return=0:abort_on_error=1:symbolize=1"`
    - `detect_leaks=0`: Gecko 1.8.1 shutdown intentionally retains singleton/arena allocations.
    - `detect_stack_use_after_return=0`: ASan FakeStack places stack locals on non-monotonic heap pages, which breaks SpiderMonkey's `JS_CHECK_STACK_SIZE` address comparison.
  - `UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1"`

## Memory-Safety and UB Fixes Landed

1. **Stack buffer overflow in WebSocket SHA-1 (`dom/src/base/shims/nsRZWebSocketShim.cpp`, `8b671823`)**:
   - `RZSHA1` wrote the 8-byte length at `tail[pad + i]` instead of `tail[pad - 8 + i]`, overflowing `tail[128]` by 8 bytes when `rem >= 56`, and read `data[i]` instead of `data[off + i]` for the final block.
2. **64-bit stack buffer overflow in WOFF2 Brotli decode (`gfx/src/shared/nsRZUserFontSet.h`, `0e1565a7`)**:
   - `RZBrotliDecodeFn` declared `PRUint32` / `PRUint32*` instead of `size_t` / `size_t*` matching `RZ_BrotliDecode`, causing an 8-byte write into a 4-byte `PRUint32 outLen` stack variable on 64-bit Linux.
3. **Heap-use-after-free in `nsBlobChannel::AsyncOpen` (`netwerk/protocol/blob/src/nsBlobChannel.cpp`, `0e1565a7`)**:
   - `mListener->OnStopRequest(...)` could drop the caller's last reference to `this` before `mListener = nsnull;` ran. Added `nsCOMPtr<nsIChannel> kungFuDeathGrip(this)`.
4. **x86-64 `XPTC_InvokeByIndex` ASan stack mismatch (`xpcom/reflect/xptcall/src/md/unix/xptcinvoke_x86_64_linux.cpp`, `0e1565a7`)**:
   - ASan instrumentation of `__builtin_alloca` inserted redzones between `[rsp]` and spilled stack arguments for XPCOM methods with more than 6 parameters (such as `RegisterFactoryLocation`). Marked `XPTC_InvokeByIndex` `no_sanitize_address` under `__SANITIZE_ADDRESS__`.
5. **64-bit alignment and FrameArena poisoning (`layout/style/nsCSSValue.h`, `layout/base/nsPresShell.cpp`, `6225a923`, `8b671823`)**:
   - Aligned `nsCSSValue::Array::First()` and `operator new` to `sizeof(void*)` so `nsCSSValue` elements are 8-byte aligned on 64-bit hosts.
   - Rounded `aSize` in `FrameArena::FreeFrame` before `memset(aPtr, 0xE5, aSize)` so 12-byte allocations on 64-bit match the 16-byte `AllocateFrame` poison check.
6. **XPConnect ASan stack limit and misaligned out-param cast (`js/src/xpconnect/src/xpcthreadcontext.cpp`, `xpcwrappedjsclass.cpp`, `6225a923`)**:
   - Raised `GetThreadStackLimit()` to 4 MB under `__SANITIZE_ADDRESS__` to account for ASan stack frames, and passed `void* pv` instead of `(nsXPTCMiniVariant*)` for 4-byte-aligned out-parameters.
7. **Startup and runtime UBSan fixes (`ac37ca85`, `847db852`, `8adc148d`, `6225a923`, `8b671823`, `0e1565a7`, `96b6cdc4`)**:
   - Guarded null/zero-length `qsort`/`memcpy` in `xpidl_typelib.c`, `prlayer.c`, `jsscript.c`, `jsemit.c`, and `jsexn.c`.
   - Fixed signed left shifts and overflows in `jsapi.h` (`INT_TO_JSVAL`), `jsbit.h` (`JS_TEST_BIT`/`SET_BIT`/`CLEAR_BIT`), `jsmath.c` (`random_next`), `prnetdb.c` (`PR_ntohll`/`PR_htonll`), `nsImageFrame.cpp` (`GetDesiredSize`), `pixman`/`cairo` (`icformat.c`, `icint.h`, `cairo-fixed.c`, `cairo-traps.c`, `cairo-font.c`, `cairo-pattern.c`, `cairo-ft-font.c`), `jpeg` (`jfdctint.c`, `jchuff.c`, `jdhuff.c`, `jidctint.c`), and `sqlite3` (`hash.c`, `vdbeaux.c`).
   - Added `eStyleStruct_BackendOnly = -1` to `nsStyleStructID` (`layout/style/nsStyleStruct.h`, `nsCSSProps.cpp`, `nsRuleNode.h`) to avoid enum load and `1 << -1` UB.

## Verification Results (ASan + UBSan)

- `RZ_BIN_DIR="$PWD/obj-linux-asan/dist/bin" python3 scripts/run_modern_tests.py`:
  - `PASS: 315  FAIL: 0  XFAIL: 0  SMOKE: 13  SKIP: 2  TOTAL: 330` (`RESULT: BASELINE OK`)
- `RZ_BIN_DIR="$PWD/obj-linux-asan/dist/bin" python3 scripts/run_reftests.py --fast`:
  - `counts: {'PASS': 12, 'FAIL': 28, 'BLANK': 0, 'ERROR': 0, 'TIMEOUT': 0, 'CRASH': 0} total=40 wall=82.2s`
