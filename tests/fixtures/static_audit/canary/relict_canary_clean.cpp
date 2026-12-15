/*
 * Static audit canary negative control: the safe equivalent of every planted
 * bug in relict_canary_xpcom.cpp. It must produce no gating finding.
 * Never built into RetroZilla. See README.md in this directory.
 */
#include "nsISupports.h"
#include "nsMemory.h"
#include "nsString.h"

class RelictCleanNode
{
public:
  RelictCleanNode() : mValue(0) {}
  PRInt32 Value() const { return mValue; }
  PRInt32 mValue;
};

PRInt32 RelictCleanDeleteAfterUse()
{
  RelictCleanNode* node = new RelictCleanNode();
  PRInt32 value = node->Value();
  delete node;
  node = nsnull;
  return value;
}

void RelictCleanArrayDelete()
{
  char* buf = new char[64];
  buf[0] = 0;
  delete[] buf;
}

nsrefcnt RelictCleanKeepReference(nsISupports* aSupports)
{
  nsISupports* raw = aSupports;
  raw->AddRef();
  nsrefcnt count = raw->AddRef();
  raw->Release();
  raw->Release();
  return count;
}

PRUnichar* RelictCleanNewArray(PRUint32 aCount, PRUint32 aStride)
{
  if (aStride == 0 || aCount > PR_UINT32_MAX / sizeof(PRUnichar) / aStride)
    return nsnull;
  return new PRUnichar[aCount * aStride];
}

char* RelictCleanMemoryAlloc(PRUint32 aLen, PRUint32 aCount)
{
  if (aCount == 0 || aLen > PR_UINT32_MAX / aCount)
    return nsnull;
  char* out = (char*) nsMemory::Alloc(aLen * aCount);
  if (!out)
    return nsnull;
  out[0] = 0;
  return out;
}

void RelictCleanKeepString(const nsAString& aValue, nsACString& aOut)
{
  NS_ConvertUTF16toUTF8 utf8(aValue);
  aOut.Assign(utf8);
}
