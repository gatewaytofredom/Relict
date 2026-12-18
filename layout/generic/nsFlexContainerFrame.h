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

/* RetroZilla (card 087): CSS Flexbox container frame. */

#ifndef nsFlexContainerFrame_h___
#define nsFlexContainerFrame_h___

#include "nsHTMLContainerFrame.h"
#include "nsAbsoluteContainingBlock.h"

class nsFlexContainerFrame : public nsHTMLContainerFrame
{
public:
  friend nsresult NS_NewFlexContainerFrame(nsIPresShell* aPresShell,
                                           nsIFrame** aNewFrame);

  // nsIFrame
  NS_IMETHOD Destroy(nsPresContext* aPresContext);
  NS_IMETHOD SetInitialChildList(nsPresContext* aPresContext,
                                 nsIAtom*       aListName,
                                 nsIFrame*      aChildList);
  NS_IMETHOD ReplaceFrame(nsIAtom*  aListName,
                          nsIFrame* aOldFrame,
                          nsIFrame* aNewFrame);
  virtual nsIAtom* GetAdditionalChildListName(PRInt32 aIndex) const;
  virtual nsIFrame* GetFirstChild(nsIAtom* aListName) const;
  NS_IMETHOD Reflow(nsPresContext*          aPresContext,
                    nsHTMLReflowMetrics&     aDesiredSize,
                    const nsHTMLReflowState& aReflowState,
                    nsReflowStatus&          aStatus);
  NS_IMETHOD AppendFrames(nsIAtom*  aListName,
                          nsIFrame* aFrameList);
  NS_IMETHOD InsertFrames(nsIAtom*  aListName,
                          nsIFrame* aPrevFrame,
                          nsIFrame* aFrameList);
  NS_IMETHOD RemoveFrame(nsIAtom*  aListName,
                         nsIFrame* aOldFrame);
  NS_IMETHOD ReflowDirtyChild(nsIPresShell* aPresShell,
                              nsIFrame*     aChild);
  // RetroZilla (card 148): paint flex items in order-modified document
  // order (stable for equal order values), matching the reflow sort.
  virtual void PaintChildren(nsPresContext*      aPresContext,
                             nsIRenderingContext& aRenderingContext,
                             const nsRect&        aDirtyRect,
                             nsFramePaintLayer    aWhichLayer,
                             PRUint32             aFlags = 0);
  virtual nsIAtom* GetType() const;
  virtual PRBool IsContainingBlock() const { return PR_TRUE; }
  virtual PRIntn GetSkipSides() const { return 0; }
#ifdef DEBUG
  NS_IMETHOD GetFrameName(nsString& aResult) const;
#endif

protected:
  nsFlexContainerFrame();
  virtual ~nsFlexContainerFrame();

  // Absolutely positioned children of a positioned flex container. They are
  // not flex items and live outside mFrames.
  nsAbsoluteContainingBlock mAbsoluteContainer;
};

nsresult NS_NewFlexContainerFrame(nsIPresShell* aPresShell,
                                  nsIFrame** aNewFrame);

#endif /* nsFlexContainerFrame_h___ */
