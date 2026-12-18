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
 * Netscape Communications Corporation.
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

#ifndef nsRZQuarterTurn_h___
#define nsRZQuarterTurn_h___

#include "nsRect.h"
#include "prtypes.h"

class nsIRenderingContext;

/*
 * The native graphics backends cannot rotate text or bitmaps, so a box turned
 * by 90, 180 or 270 degrees (an arrow icon, typically) is drawn by turning
 * the pixels beneath it the opposite way, painting it upright, and turning
 * them back.
 */
class nsRZQuarterTurn
{
public:
  nsRZQuarterTurn();

  /* Apply a box's CSS matrix to the context.  Translation with positive scale
     is drawn as is.  For rotations, flips and skews, which cannot be, the box
     is kept centered where the matrix puts its center. */
  static void Transform(nsIRenderingContext& aRC, const float aMatrix[6],
                        const nsSize& aSize);

  /* Clockwise quarter turns in a CSS matrix [a b c d e f]; 0 if the matrix
     is not a pure rotation (with uniform scale) by a quarter turn. */
  static PRInt32 FromMatrix(const float aMatrix[6]);

  /* aBox is the untransformed box in the context's current coordinates, and
     must already be centered where it should appear.  Returns PR_FALSE, and
     does nothing, if the surface cannot be read back. */
  PRBool Begin(nsIRenderingContext& aRC, const nsRect& aBox, PRInt32 aTurns);
  void End(nsIRenderingContext& aRC);

private:
  PRBool Turn(nsIRenderingContext& aRC, PRInt32 aTurns);

  nsRect  mSquare;   /* device pixels */
  PRInt32 mTurns;
};

#endif
