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

#ifndef nsHttp2Hpack_h__
#define nsHttp2Hpack_h__

#include "nscore.h"
#include "nsString.h"

class nsHttpRequestHead;
class nsHttpConnectionInfo;

// RFC 7541 HPACK encoder/decoder with dynamic table disabled
// (SETTINGS_HEADER_TABLE_SIZE = 0) for O(1) memory overhead.
class nsHttp2Hpack
{
public:
  // Encode an HTTP/1.1 request head into an HPACK header block using
  // literal-without-indexing and static table indices. reqHead supplies the
  // pseudo-headers; regular headers come from http1Head, the serialized
  // request head including any headers prefixed to the upload stream.
  static nsresult EncodeRequest(nsHttpRequestHead *reqHead,
                                nsHttpConnectionInfo *connInfo,
                                const nsCString &http1Head,
                                nsCString &outBlock);

  // Decode an HPACK response header block into an HTTP/1.1 response header
  // block (status line + headers + blank line) suitable for nsHttpTransaction.
  static nsresult DecodeResponse(const PRUint8 *data, PRUint32 len,
                                 nsCString &outHttp1Headers,
                                 PRUint16 *outStatus,
                                 PRBool aAllowMissingStatus = PR_FALSE);

  // Decode an HPACK-encoded integer with an N-bit prefix (1 <= prefix <= 8).
  static PRBool DecodeInt(const PRUint8 *data, PRUint32 len,
                          PRUint32 *offset, PRUint8 prefix,
                          PRUint32 *outVal);

  // Encode an HPACK integer with an N-bit prefix and initial byte mask.
  static void EncodeInt(nsCString &out, PRUint32 val,
                        PRUint8 prefix, PRUint8 firstByteMask);

  // Decode an HPACK string (raw or RFC 7541 Appendix B Huffman).
  static PRBool DecodeString(const PRUint8 *data, PRUint32 len,
                             PRUint32 *offset, nsCString &outStr);

  // Decode RFC 7541 Appendix B Huffman-encoded bytes.
  static PRBool DecodeHuffman(const PRUint8 *data, PRUint32 len,
                              nsCString &outStr);

  // Lookup static table entry (1..61). Returns PR_FALSE if out of range.
  static PRBool StaticEntry(PRUint32 index,
                            const char **outName,
                            const char **outValue);

  // Validate an RFC 9113 section 8.2.1 response header field name.
  static PRBool IsValidHeaderName(const char *data, PRUint32 len);

  // Validate an RFC 9113 section 8.2.1 response header field value.
  static PRBool IsValidHeaderValue(const char *data, PRUint32 len);
};

#endif // nsHttp2Hpack_h__
