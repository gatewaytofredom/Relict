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
 * RetroZilla Contributors.
 * Portions created by the Initial Developer are Copyright (C) 2026
 * the Initial Developer. All Rights Reserved.
 *
 * Contributor(s):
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

#include "nsHttp2Hpack.h"
#include "nsHttpRequestHead.h"
#include "nsHttpConnectionInfo.h"
#include "nsHttp.h"
#include "nsNetError.h"
#include "plstr.h"

struct nsHpackStaticPair {
  const char *name;
  const char *value;
};

static const nsHpackStaticPair kHpackStaticTable[61] = {
  { ":authority", "" },
  { ":method", "GET" },
  { ":method", "POST" },
  { ":path", "/" },
  { ":path", "/index.html" },
  { ":scheme", "http" },
  { ":scheme", "https" },
  { ":status", "200" },
  { ":status", "204" },
  { ":status", "206" },
  { ":status", "304" },
  { ":status", "400" },
  { ":status", "404" },
  { ":status", "500" },
  { "accept-charset", "" },
  { "accept-encoding", "gzip, deflate" },
  { "accept-language", "" },
  { "accept-ranges", "" },
  { "accept", "" },
  { "access-control-allow-origin", "" },
  { "age", "" },
  { "allow", "" },
  { "authorization", "" },
  { "cache-control", "" },
  { "content-disposition", "" },
  { "content-encoding", "" },
  { "content-language", "" },
  { "content-length", "" },
  { "content-location", "" },
  { "content-range", "" },
  { "content-type", "" },
  { "cookie", "" },
  { "date", "" },
  { "etag", "" },
  { "expect", "" },
  { "expires", "" },
  { "from", "" },
  { "host", "" },
  { "if-match", "" },
  { "if-modified-since", "" },
  { "if-none-match", "" },
  { "if-range", "" },
  { "if-unmodified-since", "" },
  { "last-modified", "" },
  { "link", "" },
  { "location", "" },
  { "max-forwards", "" },
  { "proxy-authenticate", "" },
  { "proxy-authorization", "" },
  { "range", "" },
  { "referer", "" },
  { "refresh", "" },
  { "retry-after", "" },
  { "server", "" },
  { "set-cookie", "" },
  { "strict-transport-security", "" },
  { "transfer-encoding", "" },
  { "user-agent", "" },
  { "vary", "" },
  { "via", "" },
  { "www-authenticate", "" }
};

struct nsHpackHuffSym {
  PRUint32 code;
  PRUint8  bits;
};

// RFC 7541 Appendix B Huffman table (256 byte symbols + EOS at index 256).
static const nsHpackHuffSym kHpackHuffTable[257] = {
  {0x1ff8,13},{0x7fffd8,23},{0xfffffe2,28},{0xfffffe3,28},
  {0xfffffe4,28},{0xfffffe5,28},{0xfffffe6,28},{0xfffffe7,28},
  {0xfffffe8,28},{0xffffea,24},{0x3ffffffc,30},{0xfffffe9,28},
  {0xfffffea,28},{0x3ffffffd,30},{0xfffffeb,28},{0xfffffec,28},
  {0xfffffed,28},{0xfffffee,28},{0xfffffef,28},{0xffffff0,28},
  {0xffffff1,28},{0xffffff2,28},{0x3ffffffe,30},{0xffffff3,28},
  {0xffffff4,28},{0xffffff5,28},{0xffffff6,28},{0xffffff7,28},
  {0xffffff8,28},{0xffffff9,28},{0xffffffa,28},{0xffffffb,28},
  {0x14,6},{0x3f8,10},{0x3f9,10},{0xffa,12},
  {0x1ff9,13},{0x15,6},{0xf8,8},{0x7fa,11},
  {0x3fa,10},{0x3fb,10},{0xf9,8},{0x7fb,11},
  {0xfa,8},{0x16,6},{0x17,6},{0x18,6},
  {0x0,5},{0x1,5},{0x2,5},{0x19,6},
  {0x1a,6},{0x1b,6},{0x1c,6},{0x1d,6},
  {0x1e,6},{0x1f,6},{0x5c,7},{0xfb,8},
  {0x7ffc,15},{0x20,6},{0xffb,12},{0x3fc,10},
  {0x1ffa,13},{0x21,6},{0x5d,7},{0x5e,7},
  {0x5f,7},{0x60,7},{0x61,7},{0x62,7},
  {0x63,7},{0x64,7},{0x65,7},{0x66,7},
  {0x67,7},{0x68,7},{0x69,7},{0x6a,7},
  {0x6b,7},{0x6c,7},{0x6d,7},{0x6e,7},
  {0x6f,7},{0x70,7},{0x71,7},{0x72,7},
  {0xfc,8},{0x73,7},{0xfd,8},{0x1ffb,13},
  {0x7fff0,19},{0x1ffc,13},{0x3ffc,14},{0x22,6},
  {0x7ffd,15},{0x3,5},{0x23,6},{0x4,5},
  {0x24,6},{0x5,5},{0x25,6},{0x26,6},
  {0x27,6},{0x6,5},{0x74,7},{0x75,7},
  {0x28,6},{0x29,6},{0x2a,6},{0x7,5},
  {0x2b,6},{0x76,7},{0x2c,6},{0x8,5},
  {0x9,5},{0x2d,6},{0x77,7},{0x78,7},
  {0x79,7},{0x7a,7},{0x7b,7},{0x7ffe,15},
  {0x7fc,11},{0x3ffd,14},{0x1ffd,13},{0xffffffc,28},
  {0xfffe6,20},{0x3fffd2,22},{0xfffe7,20},{0xfffe8,20},
  {0x3fffd3,22},{0x3fffd4,22},{0x3fffd5,22},{0x7fffd9,23},
  {0x3fffd6,22},{0x7fffda,23},{0x7fffdb,23},{0x7fffdc,23},
  {0x7fffdd,23},{0x7fffde,23},{0xffffeb,24},{0x7fffdf,23},
  {0xffffec,24},{0xffffed,24},{0x3fffd7,22},{0x7fffe0,23},
  {0xffffee,24},{0x7fffe1,23},{0x7fffe2,23},{0x7fffe3,23},
  {0x7fffe4,23},{0x1fffdc,21},{0x3fffd8,22},{0x7fffe5,23},
  {0x3fffd9,22},{0x7fffe6,23},{0x7fffe7,23},{0xffffef,24},
  {0x3fffda,22},{0x1fffdd,21},{0xfffe9,20},{0x3fffdb,22},
  {0x3fffdc,22},{0x7fffe8,23},{0x7fffe9,23},{0x1fffde,21},
  {0x7fffea,23},{0x3fffdd,22},{0x3fffde,22},{0xfffff0,24},
  {0x1fffdf,21},{0x3fffdf,22},{0x7fffeb,23},{0x7fffec,23},
  {0x1fffe0,21},{0x1fffe1,21},{0x3fffe0,22},{0x1fffe2,21},
  {0x7fffed,23},{0x3fffe1,22},{0x7fffee,23},{0x7fffef,23},
  {0xfffea,20},{0x3fffe2,22},{0x3fffe3,22},{0x3fffe4,22},
  {0x7ffff0,23},{0x3fffe5,22},{0x3fffe6,22},{0x7ffff1,23},
  {0x3ffffe0,26},{0x3ffffe1,26},{0xfffeb,20},{0x7fff1,19},
  {0x3fffe7,22},{0x7ffff2,23},{0x3fffe8,22},{0x1ffffec,25},
  {0x3ffffe2,26},{0x3ffffe3,26},{0x3ffffe4,26},{0x7ffffde,27},
  {0x7ffffdf,27},{0x3ffffe5,26},{0xfffff1,24},{0x1ffffed,25},
  {0x7fff2,19},{0x1fffe3,21},{0x3ffffe6,26},{0x7ffffe0,27},
  {0x7ffffe1,27},{0x3ffffe7,26},{0x7ffffe2,27},{0xfffff2,24},
  {0x1fffe4,21},{0x1fffe5,21},{0x3ffffe8,26},{0x3ffffe9,26},
  {0xffffffd,28},{0x7ffffe3,27},{0x7ffffe4,27},{0x7ffffe5,27},
  {0xfffec,20},{0xfffff3,24},{0xfffed,20},{0x1fffe6,21},
  {0x3fffe9,22},{0x1fffe7,21},{0x1fffe8,21},{0x7ffff3,23},
  {0x3fffea,22},{0x3fffeb,22},{0x1ffffee,25},{0x1ffffef,25},
  {0xfffff4,24},{0xfffff5,24},{0x3ffffea,26},{0x7ffff4,23},
  {0x3ffffeb,26},{0x7ffffe6,27},{0x3ffffec,26},{0x3ffffed,26},
  {0x7ffffe7,27},{0x7ffffe8,27},{0x7ffffe9,27},{0x7ffffea,27},
  {0x7ffffeb,27},{0xffffffe,28},{0x7ffffec,27},{0x7ffffed,27},
  {0x7ffffee,27},{0x7ffffef,27},{0x7fffff0,27},{0x3ffffee,26},
  {0x3fffffff,30}
};

struct nsHpackHuffNode {
  PRInt16 child[2];
  PRInt16 sym;
};

static nsHpackHuffNode gHuffTrie[514];
static PRBool gHuffTrieReady = PR_FALSE;

static void
EnsureHuffTrie()
{
  if (gHuffTrieReady) {
    return;
  }
  PRInt32 nextNode = 1;
  gHuffTrie[0].child[0] = -1;
  gHuffTrie[0].child[1] = -1;
  gHuffTrie[0].sym = -1;

  PRInt32 s;
  for (s = 0; s < 257; ++s) {
    PRUint32 code = kHpackHuffTable[s].code;
    PRUint8 bits = kHpackHuffTable[s].bits;
    PRInt32 cur = 0;
    PRInt32 b;
    for (b = PRInt32(bits) - 1; b >= 0; --b) {
      PRInt32 bit = (code >> b) & 1;
      if (gHuffTrie[cur].child[bit] < 0) {
        gHuffTrie[nextNode].child[0] = -1;
        gHuffTrie[nextNode].child[1] = -1;
        gHuffTrie[nextNode].sym = -1;
        gHuffTrie[cur].child[bit] = PRInt16(nextNode);
        nextNode++;
      }
      cur = gHuffTrie[cur].child[bit];
    }
    gHuffTrie[cur].sym = PRInt16(s);
  }
  gHuffTrieReady = PR_TRUE;
}

PRBool
nsHttp2Hpack::StaticEntry(PRUint32 index, const char **outName, const char **outValue)
{
  if (index < 1 || index > 61) {
    return PR_FALSE;
  }
  *outName = kHpackStaticTable[index - 1].name;
  *outValue = kHpackStaticTable[index - 1].value;
  return PR_TRUE;
}

PRBool
nsHttp2Hpack::DecodeInt(const PRUint8 *data, PRUint32 len,
                        PRUint32 *offset, PRUint8 prefix,
                        PRUint32 *outVal)
{
  if (*offset >= len || prefix < 1 || prefix > 8) {
    return PR_FALSE;
  }
  PRUint32 mask = (PRUint32(1) << prefix) - 1;
  PRUint32 val = data[*offset] & mask;
  (*offset)++;

  if (val < mask) {
    *outVal = val;
    return PR_TRUE;
  }

  PRUint32 shift = 0;
  while (*offset < len) {
    PRUint8 b = data[*offset];
    (*offset)++;
    if (shift >= 28) {
      return PR_FALSE;
    }
    val += PRUint32(b & 0x7f) << shift;
    shift += 7;
    if ((b & 0x80) == 0) {
      *outVal = val;
      return PR_TRUE;
    }
  }
  return PR_FALSE;
}

void
nsHttp2Hpack::EncodeInt(nsCString &out, PRUint32 val,
                        PRUint8 prefix, PRUint8 firstByteMask)
{
  PRUint32 mask = (PRUint32(1) << prefix) - 1;
  if (val < mask) {
    char c = char(firstByteMask | PRUint8(val));
    out.Append(&c, 1);
    return;
  }

  char first = char(firstByteMask | PRUint8(mask));
  out.Append(&first, 1);
  val -= mask;
  while (val >= 128) {
    char c = char((val & 0x7f) | 0x80);
    out.Append(&c, 1);
    val >>= 7;
  }
  char last = char(val);
  out.Append(&last, 1);
}

PRBool
nsHttp2Hpack::DecodeHuffman(const PRUint8 *data, PRUint32 len, nsCString &outStr)
{
  EnsureHuffTrie();
  outStr.Truncate();

  PRInt32 cur = 0;
  PRUint32 curBits = 0;
  PRBool allOnes = PR_TRUE;
  PRUint32 i;
  for (i = 0; i < len; ++i) {
    PRUint8 byteVal = data[i];
    PRInt32 bitIdx;
    for (bitIdx = 7; bitIdx >= 0; --bitIdx) {
      PRInt32 bit = (byteVal >> bitIdx) & 1;
      if (bit == 0) {
        allOnes = PR_FALSE;
      }
      curBits++;
      cur = gHuffTrie[cur].child[bit];
      if (cur < 0) {
        return PR_FALSE;
      }
      if (gHuffTrie[cur].sym >= 0) {
        if (gHuffTrie[cur].sym == 256) {
          return PR_FALSE;
        }
        char ch = char(gHuffTrie[cur].sym);
        outStr.Append(&ch, 1);
        cur = 0;
        curBits = 0;
        allOnes = PR_TRUE;
      }
    }
  }

  if (cur != 0) {
    if (curBits > 7 || !allOnes) {
      return PR_FALSE;
    }
  }
  return PR_TRUE;
}

PRBool
nsHttp2Hpack::DecodeString(const PRUint8 *data, PRUint32 len,
                           PRUint32 *offset, nsCString &outStr)
{
  if (*offset >= len) {
    return PR_FALSE;
  }
  PRBool huffman = (data[*offset] & 0x80) != 0;
  PRUint32 strLen = 0;
  if (!DecodeInt(data, len, offset, 7, &strLen)) {
    return PR_FALSE;
  }
  if (*offset + strLen > len) {
    return PR_FALSE;
  }
  if (huffman) {
    if (!DecodeHuffman(data + *offset, strLen, outStr)) {
      return PR_FALSE;
    }
  } else {
    outStr.Assign(NS_REINTERPRET_CAST(const char *, data + *offset), strLen);
  }
  *offset += strLen;
  return PR_TRUE;
}

static void
AppendLowerHeaderName(nsCString &out, const char *name)
{
  while (*name) {
    char c = *name++;
    if (c >= 'A' && c <= 'Z') {
      c = char(c + ('a' - 'A'));
    }
    out.Append(&c, 1);
  }
}

static void
EncodeLiteralHeader(nsCString &out, PRUint32 staticNameIdx,
                    const char *name, const nsACString &value)
{
  if (staticNameIdx > 0) {
    nsHttp2Hpack::EncodeInt(out, staticNameIdx, 4, 0x00);
  } else {
    char zero = 0x00;
    out.Append(&zero, 1);
    nsCAutoString lowerName;
    AppendLowerHeaderName(lowerName, name);
    nsHttp2Hpack::EncodeInt(out, lowerName.Length(), 7, 0x00);
    out.Append(lowerName);
  }

  nsCAutoString valCopy(value);
  nsHttp2Hpack::EncodeInt(out, valCopy.Length(), 7, 0x00);
  out.Append(valCopy);
}

static PRUint32
FindStaticNameIndex(const char *name)
{
  PRUint32 i;
  for (i = 14; i < 61; ++i) {
    if (PL_strcasecmp(name, kHpackStaticTable[i].name) == 0) {
      return i + 1;
    }
  }
  return 0;
}

nsresult
nsHttp2Hpack::EncodeRequest(nsHttpRequestHead *reqHead,
                            nsHttpConnectionInfo *connInfo,
                            const nsCString &http1Head,
                            nsCString &outBlock)
{
  if (!reqHead || !connInfo) {
    return NS_ERROR_INVALID_ARG;
  }
  outBlock.Truncate();

  // :method
  const char *method = reqHead->Method();
  if (PL_strcmp(method, "GET") == 0) {
    EncodeInt(outBlock, 2, 7, 0x80);
  } else if (PL_strcmp(method, "POST") == 0) {
    EncodeInt(outBlock, 3, 7, 0x80);
  } else {
    EncodeLiteralHeader(outBlock, 2, nsnull, nsDependentCString(method));
  }

  // :scheme
  if (connInfo->UsingSSL()) {
    EncodeInt(outBlock, 7, 7, 0x80); // https
  } else {
    EncodeInt(outBlock, 6, 7, 0x80); // http
  }

  // :path
  const nsCSubstring &uri = reqHead->RequestURI();
  if (uri.EqualsLiteral("/")) {
    EncodeInt(outBlock, 4, 7, 0x80);
  } else if (uri.EqualsLiteral("/index.html")) {
    EncodeInt(outBlock, 5, 7, 0x80);
  } else {
    EncodeLiteralHeader(outBlock, 4, nsnull, uri);
  }

  // :authority
  const char *hostHdr = reqHead->PeekHeader(nsHttp::Host);
  nsCAutoString authority;
  if (hostHdr && *hostHdr) {
    authority.Assign(hostHdr);
  } else {
    authority.Assign(connInfo->Host());
    if (connInfo->Port() != (connInfo->UsingSSL() ? 443 : 80)) {
      authority.Append(':');
      authority.AppendInt(connInfo->Port());
    }
  }
  EncodeLiteralHeader(outBlock, 1, nsnull, authority);

  // Regular request headers, taken from the serialized HTTP/1.1 head and not
  // from reqHead: form submissions carry Content-Type and Content-Length at the
  // front of the upload stream, so reqHead never sees them.
  const char *line = PL_strstr(http1Head.get(), "\r\n"); // skip request line
  while (line) {
    line += 2;
    const char *end = PL_strstr(line, "\r\n");
    if (!end || end == line) {
      break;
    }

    const char *colon = line;
    while (colon < end && *colon != ':') {
      ++colon;
    }
    if (colon > line && colon < end) {
      nsCAutoString name, val;
      name.Assign(line, PRUint32(colon - line));
      const char *v = colon + 1;
      while (v < end && (*v == ' ' || *v == '\t')) {
        ++v;
      }
      val.Assign(v, PRUint32(end - v));

      PRBool skip =
          !PL_strcasecmp(name.get(), nsHttp::Host) ||
          !PL_strcasecmp(name.get(), nsHttp::Connection) ||
          !PL_strcasecmp(name.get(), nsHttp::Proxy_Connection) ||
          !PL_strcasecmp(name.get(), nsHttp::Proxy_Authorization) ||
          !PL_strcasecmp(name.get(), nsHttp::Keep_Alive) ||
          !PL_strcasecmp(name.get(), nsHttp::Transfer_Encoding) ||
          !PL_strcasecmp(name.get(), nsHttp::Upgrade) ||
          (!PL_strcasecmp(name.get(), nsHttp::TE) &&
           PL_strcasecmp(val.get(), "trailers") != 0);
      if (!skip) {
        PRUint32 idx = FindStaticNameIndex(name.get());
        EncodeLiteralHeader(outBlock, idx, name.get(), val);
      }
    }
    line = end;
  }

  return NS_OK;
}

PRBool
nsHttp2Hpack::IsValidHeaderName(const char *data, PRUint32 len)
{
  if (!data || len == 0) {
    return PR_FALSE;
  }
  PRUint32 start = 0;
  if (data[0] == ':') {
    if (len == 1) {
      return PR_FALSE;
    }
    start = 1;
  }
  PRUint32 i;
  for (i = start; i < len; ++i) {
    PRUint8 c = PRUint8(data[i]);
    if (c <= 0x20 || c >= 0x7f || (c >= 'A' && c <= 'Z') || c == ':') {
      return PR_FALSE;
    }
  }
  return PR_TRUE;
}

PRBool
nsHttp2Hpack::IsValidHeaderValue(const char *data, PRUint32 len)
{
  if (!data && len > 0) {
    return PR_FALSE;
  }
  // Reject NUL, LF, and CR per RFC 9113 section 8.2.1. Leading/trailing OWS
  // is left intact for web compatibility (nsHttpHeaderArray trims it).
  PRUint32 i;
  for (i = 0; i < len; ++i) {
    PRUint8 c = PRUint8(data[i]);
    if (c == 0x00 || c == 0x0a || c == 0x0d) {
      return PR_FALSE;
    }
  }
  return PR_TRUE;
}

nsresult
nsHttp2Hpack::DecodeResponse(const PRUint8 *data, PRUint32 len,
                             nsCString &outHttp1Headers,
                             PRUint16 *outStatus,
                             PRBool aAllowMissingStatus)
{
  outHttp1Headers.Truncate();
  if (outStatus) {
    *outStatus = 0;
  }

  nsCAutoString statusStr;
  nsCString headerLines;
  PRUint32 offset = 0;

  while (offset < len) {
    PRUint8 first = data[offset];
    nsCAutoString name;
    nsCAutoString value;

    if (first & 0x80) {
      // Indexed Header Field
      PRUint32 idx = 0;
      if (!DecodeInt(data, len, &offset, 7, &idx) || idx == 0) {
        return NS_ERROR_NET_RESET;
      }
      const char *sname = nsnull;
      const char *sval = nsnull;
      if (!StaticEntry(idx, &sname, &sval)) {
        return NS_ERROR_NET_RESET;
      }
      name.Assign(sname);
      value.Assign(sval);
    } else if ((first & 0xe0) == 0x20) {
      // Dynamic Table Size Update (must be 0 since HEADER_TABLE_SIZE=0)
      PRUint32 newSize = 0;
      if (!DecodeInt(data, len, &offset, 5, &newSize) || newSize > 0) {
        return NS_ERROR_NET_RESET;
      }
      continue;
    } else {
      // Literal Header Field (with/without/never indexing)
      PRUint8 prefix = ((first & 0xc0) == 0x40) ? 6 : 4;
      PRUint32 nameIdx = 0;
      if (!DecodeInt(data, len, &offset, prefix, &nameIdx)) {
        return NS_ERROR_NET_RESET;
      }
      if (nameIdx > 0) {
        const char *sname = nsnull;
        const char *sval = nsnull;
        if (!StaticEntry(nameIdx, &sname, &sval)) {
          return NS_ERROR_NET_RESET;
        }
        name.Assign(sname);
      } else {
        if (!DecodeString(data, len, &offset, name)) {
          return NS_ERROR_NET_RESET;
        }
      }
      if (!DecodeString(data, len, &offset, value)) {
        return NS_ERROR_NET_RESET;
      }
    }

    if (!IsValidHeaderName(name.get(), name.Length()) ||
        !IsValidHeaderValue(value.get(), value.Length())) {
      return NS_ERROR_NET_INTERRUPT;
    }

    if (name.EqualsLiteral(":status")) {
      statusStr = value;
    } else if (name.CharAt(0) != ':') {
      headerLines.Append(name);
      headerLines.AppendLiteral(": ");
      headerLines.Append(value);
      headerLines.AppendLiteral("\r\n");
    }
  }

  if (statusStr.IsEmpty()) {
    if (aAllowMissingStatus) {
      if (outStatus) {
        *outStatus = 0;
      }
      return NS_OK;
    }
    return NS_ERROR_NET_INTERRUPT;
  }
  PRInt32 err = 0;
  PRInt32 parsedStatus = statusStr.ToInteger(&err);
  if (NS_FAILED(err) || parsedStatus < 100 || parsedStatus > 599) {
    return NS_ERROR_NET_INTERRUPT;
  }
  if (outStatus) {
    *outStatus = PRUint16(parsedStatus);
  }

  outHttp1Headers.AssignLiteral("HTTP/1.1 ");
  outHttp1Headers.Append(statusStr);
  outHttp1Headers.AppendLiteral(" OK\r\n");
  outHttp1Headers.Append(headerLines);
  outHttp1Headers.AppendLiteral("\r\n");
  return NS_OK;
}
