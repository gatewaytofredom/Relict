/*
 * Static audit canary: DELIBERATELY VULNERABLE CODE. Never built into
 * RetroZilla (no Makefile.in lists it). See README.md in this directory.
 * Each planted bug is marked RELICT-CANARY:<id> on the line analyzers report.
 */
#include <string.h>
#include "nsISupports.h"
#include "nsMemory.h"
#include "nsString.h"

extern const char* gRelictCanaryUserInput;

class RelictCanaryNode
{
public:
  RelictCanaryNode() : mValue(0) {}
  PRInt32 Value() const { return mValue; }
  PRInt32 mValue;
};

PRInt32 RelictCanaryDeleteThenUse()
{
  RelictCanaryNode* node = new RelictCanaryNode();
  delete node;
  return node->Value(); /* RELICT-CANARY:cpp-use-after-delete */
}

void RelictCanaryDoubleDelete()
{
  char* buf = new char[32];
  buf[0] = 0;
  delete[] buf;
  delete[] buf; /* RELICT-CANARY:cpp-double-delete */
}

void RelictCanaryMismatchedDelete()
{
  char* buf = new char[64];
  buf[0] = 0;
  delete buf; /* RELICT-CANARY:mismatched-new-delete */
}

/* A refcounted object deletes itself when its last reference is released. */
class RelictCanaryRefCounted : public nsISupports
{
public:
  NS_DECL_ISUPPORTS
  RelictCanaryRefCounted() : mValue(7) {}
  PRInt32 mValue;
};
NS_IMPL_ISUPPORTS0(RelictCanaryRefCounted)

/* The only reference is dropped and the object is touched again. */
PRInt32 RelictCanaryReleaseThenUse()
{
  RelictCanaryRefCounted* obj = new RelictCanaryRefCounted();
  NS_ADDREF(obj);
  obj->Release();
  return obj->mValue; /* RELICT-CANARY:xpcom-release-then-use */
}

PRUnichar* RelictCanaryNewArrayOverflow(PRUint32 aCount, PRUint32 aStride)
{
  return new PRUnichar[aCount * aStride]; /* RELICT-CANARY:new-array-overflow */
}

char* RelictCanaryMemoryAlloc(PRUint32 aLen, PRUint32 aCount)
{
  char* out = (char*) nsMemory::Alloc(aLen * aCount); /* RELICT-CANARY:nsmemory-alloc-overflow */
  if (!out)
    return nsnull;
  out[0] = 0;
  return out;
}

/* The temporary NS_ConvertUTF16toUTF8 dies at the end of the statement. */
const char* RelictCanaryDanglingGet(const nsAString& aValue)
{
  const char* utf8 = NS_ConvertUTF16toUTF8(aValue).get(); /* RELICT-CANARY:dangling-temporary-get */
  return utf8;
}

/* A blanket NOLINT must not hide the unbounded copy on the same line. */
int RelictCanaryHiddenCopy() { char b[4]; strcpy(b, gRelictCanaryUserInput); return b[0]; } // NOLINT RELICT-CANARY:nolint-blanket
