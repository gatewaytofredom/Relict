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
 * The Original Code is mozilla.org code.
 *
 * The Initial Developer of the Original Code is
 * Netscape Communications Corporation.
 * Portions created by the Initial Developer are Copyright (C) 1999
 * the Initial Developer. All Rights Reserved.
 *
 * Contributor(s):
 *   Mats Palmgren <mats.palmgren@bredband.net>
 *
 * Alternatively, the contents of this file may be used under the terms of
 * either of the GNU General Public License Version 2 or later (the "GPL"),
 * or the GNU Lesser General Public License Version 2.1 or later (the "LGPL"),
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

/******

  This file contains the list of all parsed CSS properties.  It is
  designed to be used as inline input through the magic of C
  preprocessing.  All entries must be enclosed in the appropriate
  CSS_PROP_* macro which will have cruel and unusual things done to it.
  It is recommended (but not strictly necessary) to keep all entries in
  alphabetical order.

  The arguments to CSS_PROP_* are:

  1. 'name' entries represent a CSS property name and *must* use only
  lowercase characters.

  2. 'id' should be the same as 'name' except that all hyphens ('-')
  in 'name' are converted to underscores ('_') in 'id'. This lets us
  do nice things with the macros without having to copy/convert strings
  at runtime.  These are the names used for the enum values of the
  nsCSSProperty enumeration defined in nsCSSProps.h.

  3. 'method' is designed to be as input for CSS2Properties and similar
  callers.  It must always be the same as 'name' except it must use
  InterCaps and all hyphens ('-') must be removed.

  4. 'datastruct' says which nsRuleData* struct this property goes in.

  5. 'member' gives the name of the member variable in the nsRuleData
  struct.

  6. 'type' gives the |nsCSSType| of the data in the nsRuleData struct
  and in the nsCSSDeclaration backend.

  7. 'kwtable', which is either nsnull or the name of the appropriate
  keyword table member of class nsCSSProps, for use in
  nsCSSProps::LookupPropertyValue.

 ******/


/*************************************************************************/


// XXX Should we really be using CSS_PROP_SHORTHAND for 'border-spacing',
// 'background-position', and 'size'?


// All includers must explicitly define CSS_PROP_NOTIMPLEMENTED if they
// want this.  (Only the DOM cares.)
#ifndef CSS_PROP_NOTIMPLEMENTED
#define CSS_PROP_NOTIMPLEMENTED(name_, id_, method_) /* nothing */
#define DEFINED_CSS_PROP_NOTIMPLEMENTED
#endif

// All includers must explicitly define CSS_PROP_SHORTHAND if they
// want it.
#ifndef CSS_PROP_SHORTHAND
#define CSS_PROP_SHORTHAND(name_, id_, method_) /* nothing */
#define DEFINED_CSS_PROP_SHORTHAND
#endif


// Callers may define CSS_PROP_LIST_EXCLUDE_INTERNAL if they want to
// exclude internal properties that are not represented in the DOM (only
// the DOM style code defines this).

// A caller who wants all the properties can define the |CSS_PROP|
// macro.
#ifdef CSS_PROP

#define USED_CSS_PROP
#define CSS_PROP_FONT(name_, id_, method_, datastruct_, member_, type_, kwtable_) CSS_PROP(name_, id_, method_, datastruct_, member_, type_, kwtable_)
#define CSS_PROP_COLOR(name_, id_, method_, datastruct_, member_, type_, kwtable_) CSS_PROP(name_, id_, method_, datastruct_, member_, type_, kwtable_)
#define CSS_PROP_BACKGROUND(name_, id_, method_, datastruct_, member_, type_, kwtable_) CSS_PROP(name_, id_, method_, datastruct_, member_, type_, kwtable_)
#define CSS_PROP_LIST(name_, id_, method_, datastruct_, member_, type_, kwtable_) CSS_PROP(name_, id_, method_, datastruct_, member_, type_, kwtable_)
#define CSS_PROP_POSITION(name_, id_, method_, datastruct_, member_, type_, kwtable_) CSS_PROP(name_, id_, method_, datastruct_, member_, type_, kwtable_)
#define CSS_PROP_TEXT(name_, id_, method_, datastruct_, member_, type_, kwtable_) CSS_PROP(name_, id_, method_, datastruct_, member_, type_, kwtable_)
#define CSS_PROP_TEXTRESET(name_, id_, method_, datastruct_, member_, type_, kwtable_) CSS_PROP(name_, id_, method_, datastruct_, member_, type_, kwtable_)
#define CSS_PROP_DISPLAY(name_, id_, method_, datastruct_, member_, type_, kwtable_) CSS_PROP(name_, id_, method_, datastruct_, member_, type_, kwtable_)
#define CSS_PROP_VISIBILITY(name_, id_, method_, datastruct_, member_, type_, kwtable_) CSS_PROP(name_, id_, method_, datastruct_, member_, type_, kwtable_)
#define CSS_PROP_CONTENT(name_, id_, method_, datastruct_, member_, type_, kwtable_) CSS_PROP(name_, id_, method_, datastruct_, member_, type_, kwtable_)
#define CSS_PROP_QUOTES(name_, id_, method_, datastruct_, member_, type_, kwtable_) CSS_PROP(name_, id_, method_, datastruct_, member_, type_, kwtable_)
#define CSS_PROP_USERINTERFACE(name_, id_, method_, datastruct_, member_, type_, kwtable_) CSS_PROP(name_, id_, method_, datastruct_, member_, type_, kwtable_)
#define CSS_PROP_UIRESET(name_, id_, method_, datastruct_, member_, type_, kwtable_) CSS_PROP(name_, id_, method_, datastruct_, member_, type_, kwtable_)
#define CSS_PROP_TABLE(name_, id_, method_, datastruct_, member_, type_, kwtable_) CSS_PROP(name_, id_, method_, datastruct_, member_, type_, kwtable_)
#define CSS_PROP_TABLEBORDER(name_, id_, method_, datastruct_, member_, type_, kwtable_) CSS_PROP(name_, id_, method_, datastruct_, member_, type_, kwtable_)
#define CSS_PROP_MARGIN(name_, id_, method_, datastruct_, member_, type_, kwtable_) CSS_PROP(name_, id_, method_, datastruct_, member_, type_, kwtable_)
#define CSS_PROP_PADDING(name_, id_, method_, datastruct_, member_, type_, kwtable_) CSS_PROP(name_, id_, method_, datastruct_, member_, type_, kwtable_)
#define CSS_PROP_BORDER(name_, id_, method_, datastruct_, member_, type_, kwtable_) CSS_PROP(name_, id_, method_, datastruct_, member_, type_, kwtable_)
#define CSS_PROP_OUTLINE(name_, id_, method_, datastruct_, member_, type_, kwtable_) CSS_PROP(name_, id_, method_, datastruct_, member_, type_, kwtable_)
#define CSS_PROP_XUL(name_, id_, method_, datastruct_, member_, type_, kwtable_) CSS_PROP(name_, id_, method_, datastruct_, member_, type_, kwtable_)
#define CSS_PROP_COLUMN(name_, id_, method_, datastruct_, member_, type_, kwtable_) CSS_PROP(name_, id_, method_, datastruct_, member_, type_, kwtable_)
#define CSS_PROP_SVG(name_, id_, method_, datastruct_, member_, type_, kwtable_) CSS_PROP(name_, id_, method_, datastruct_, member_, type_, kwtable_)
#define CSS_PROP_SVGRESET(name_, id_, method_, datastruct_, member_, type_, kwtable_) CSS_PROP(name_, id_, method_, datastruct_, member_, type_, kwtable_)

// For properties that are stored in the CSS backend but are not
// computed.  An includer may define this in addition to CSS_PROP, but
// otherwise we treat it as the same.
#ifndef CSS_PROP_BACKENDONLY
#define CSS_PROP_BACKENDONLY(name_, id_, method_, datastruct_, member_, type_, kwtable_) CSS_PROP(name_, id_, method_, datastruct_, member_, type_, kwtable_)
#define DEFINED_CSS_PROP_BACKENDONLY
#endif

#else /* !defined(CSS_PROP) */

// An includer who does not define CSS_PROP can define any or all of the
// per-struct macros that are equivalent to it, and the rest will be
// ignored.

#ifndef CSS_PROP_FONT
#define CSS_PROP_FONT(name_, id_, method_, datastruct_, member_, type_, kwtable_) /* nothing */
#define DEFINED_CSS_PROP_FONT
#endif
#ifndef CSS_PROP_COLOR
#define CSS_PROP_COLOR(name_, id_, method_, datastruct_, member_, type_, kwtable_) /* nothing */
#define DEFINED_CSS_PROP_COLOR
#endif
#ifndef CSS_PROP_BACKGROUND
#define CSS_PROP_BACKGROUND(name_, id_, method_, datastruct_, member_, type_, kwtable_) /* nothing */
#define DEFINED_CSS_PROP_BACKGROUND
#endif
#ifndef CSS_PROP_LIST
#define CSS_PROP_LIST(name_, id_, method_, datastruct_, member_, type_, kwtable_) /* nothing */
#define DEFINED_CSS_PROP_LIST
#endif
#ifndef CSS_PROP_POSITION
#define CSS_PROP_POSITION(name_, id_, method_, datastruct_, member_, type_, kwtable_) /* nothing */
#define DEFINED_CSS_PROP_POSITION
#endif
#ifndef CSS_PROP_TEXT
#define CSS_PROP_TEXT(name_, id_, method_, datastruct_, member_, type_, kwtable_) /* nothing */
#define DEFINED_CSS_PROP_TEXT
#endif
#ifndef CSS_PROP_TEXTRESET
#define CSS_PROP_TEXTRESET(name_, id_, method_, datastruct_, member_, type_, kwtable_) /* nothing */
#define DEFINED_CSS_PROP_TEXTRESET
#endif
#ifndef CSS_PROP_DISPLAY
#define CSS_PROP_DISPLAY(name_, id_, method_, datastruct_, member_, type_, kwtable_) /* nothing */
#define DEFINED_CSS_PROP_DISPLAY
#endif
#ifndef CSS_PROP_VISIBILITY
#define CSS_PROP_VISIBILITY(name_, id_, method_, datastruct_, member_, type_, kwtable_) /* nothing */
#define DEFINED_CSS_PROP_VISIBILITY
#endif
#ifndef CSS_PROP_CONTENT
#define CSS_PROP_CONTENT(name_, id_, method_, datastruct_, member_, type_, kwtable_) /* nothing */
#define DEFINED_CSS_PROP_CONTENT
#endif
#ifndef CSS_PROP_QUOTES
#define CSS_PROP_QUOTES(name_, id_, method_, datastruct_, member_, type_, kwtable_) /* nothing */
#define DEFINED_CSS_PROP_QUOTES
#endif
#ifndef CSS_PROP_USERINTERFACE
#define CSS_PROP_USERINTERFACE(name_, id_, method_, datastruct_, member_, type_, kwtable_) /* nothing */
#define DEFINED_CSS_PROP_USERINTERFACE
#endif
#ifndef CSS_PROP_UIRESET
#define CSS_PROP_UIRESET(name_, id_, method_, datastruct_, member_, type_, kwtable_) /* nothing */
#define DEFINED_CSS_PROP_UIRESET
#endif
#ifndef CSS_PROP_TABLE
#define CSS_PROP_TABLE(name_, id_, method_, datastruct_, member_, type_, kwtable_) /* nothing */
#define DEFINED_CSS_PROP_TABLE
#endif
#ifndef CSS_PROP_TABLEBORDER
#define CSS_PROP_TABLEBORDER(name_, id_, method_, datastruct_, member_, type_, kwtable_) /* nothing */
#define DEFINED_CSS_PROP_TABLEBORDER
#endif
#ifndef CSS_PROP_MARGIN
#define CSS_PROP_MARGIN(name_, id_, method_, datastruct_, member_, type_, kwtable_) /* nothing */
#define DEFINED_CSS_PROP_MARGIN
#endif
#ifndef CSS_PROP_PADDING
#define CSS_PROP_PADDING(name_, id_, method_, datastruct_, member_, type_, kwtable_) /* nothing */
#define DEFINED_CSS_PROP_PADDING
#endif
#ifndef CSS_PROP_BORDER
#define CSS_PROP_BORDER(name_, id_, method_, datastruct_, member_, type_, kwtable_) /* nothing */
#define DEFINED_CSS_PROP_BORDER
#endif
#ifndef CSS_PROP_OUTLINE
#define CSS_PROP_OUTLINE(name_, id_, method_, datastruct_, member_, type_, kwtable_) /* nothing */
#define DEFINED_CSS_PROP_OUTLINE
#endif
#ifndef CSS_PROP_XUL
#define CSS_PROP_XUL(name_, id_, method_, datastruct_, member_, type_, kwtable_) /* nothing */
#define DEFINED_CSS_PROP_XUL
#endif
#ifndef CSS_PROP_COLUMN
#define CSS_PROP_COLUMN(name_, id_, method_, datastruct_, member_, type_, kwtable_) /* nothing */
#define DEFINED_CSS_PROP_COLUMN
#endif
#ifndef CSS_PROP_SVG
#define CSS_PROP_SVG(name_, id_, method_, datastruct_, member_, type_, kwtable_) /* nothing */
#define DEFINED_CSS_PROP_SVG
#endif
#ifndef CSS_PROP_SVGRESET
#define CSS_PROP_SVGRESET(name_, id_, method_, datastruct_, member_, type_, kwtable_) /* nothing */
#define DEFINED_CSS_PROP_SVGRESET
#endif

#ifndef CSS_PROP_BACKENDONLY
#define CSS_PROP_BACKENDONLY(name_, id_, method_, datastruct_, member_, type_, kwtable_) /* nothing */
#define DEFINED_CSS_PROP_BACKENDONLY
#endif

#endif /* !defined(CSS_PROP) */

/*************************************************************************/

// For notes XXX bug 3935 below, the names being parsed do not correspond
// to the constants used internally.  It would be nice to bring the
// constants into line sometime.

// The parser will refuse to parse properties marked with -x-.

// Those marked XXX bug 48973 are CSS2 properties that we support
// differently from the spec for UI requirements.  If we ever
// support them correctly the old constants need to be renamed and
// new ones should be entered.

CSS_PROP_DISPLAY(-moz-appearance, appearance, MozAppearance, Display, mAppearance, eCSSType_Value, kAppearanceKTable)

/* RetroZilla (card 035): CSS 2D transforms */
CSS_PROP_DISPLAY(transform, transform, Transform, Display, mTransform, eCSSType_Value, nsnull)
CSS_PROP_DISPLAY(transform-origin, transform_origin, TransformOrigin, Display, mTransformOrigin, eCSSType_Value, nsnull)
/* RetroZilla (card 036) */
CSS_PROP_DISPLAY(object-fit, object_fit, ObjectFit, Display, mObjectFit, eCSSType_Value, nsnull)
/* RetroZilla: object-position (aligns object-fit images inside the content
   box).  Stored as an nsCSSValue array of 1-2 position components. */
CSS_PROP_DISPLAY(object-position, object_position, ObjectPosition, Display, mObjectPosition, eCSSType_Value, nsnull)
CSS_PROP_SHORTHAND(-moz-border-radius, _moz_border_radius, MozBorderRadius)
CSS_PROP_BORDER(-moz-border-radius-topleft, _moz_border_radius_topLeft, MozBorderRadiusTopleft, Margin, mBorderRadius.mTop, eCSSType_Value, nsnull)
CSS_PROP_BORDER(-moz-border-radius-topright, _moz_border_radius_topRight, MozBorderRadiusTopright, Margin, mBorderRadius.mRight, eCSSType_Value, nsnull)
CSS_PROP_BORDER(-moz-border-radius-bottomleft, _moz_border_radius_bottomLeft, MozBorderRadiusBottomleft, Margin, mBorderRadius.mLeft, eCSSType_Value, nsnull)
CSS_PROP_BORDER(-moz-border-radius-bottomright, _moz_border_radius_bottomRight, MozBorderRadiusBottomright, Margin, mBorderRadius.mBottom, eCSSType_Value, nsnull)
CSS_PROP_SHORTHAND(-moz-outline-radius, _moz_outline_radius, MozOutlineRadius)
CSS_PROP_OUTLINE(-moz-outline-radius-topleft, _moz_outline_radius_topLeft, MozOutlineRadiusTopleft, Margin, mOutlineRadius.mTop, eCSSType_Value, nsnull)
CSS_PROP_OUTLINE(-moz-outline-radius-topright, _moz_outline_radius_topRight, MozOutlineRadiusTopright, Margin, mOutlineRadius.mRight, eCSSType_Value, nsnull)
CSS_PROP_OUTLINE(-moz-outline-radius-bottomleft, _moz_outline_radius_bottomLeft, MozOutlineRadiusBottomleft, Margin, mOutlineRadius.mLeft, eCSSType_Value, nsnull)
CSS_PROP_OUTLINE(-moz-outline-radius-bottomright, _moz_outline_radius_bottomRight, MozOutlineRadiusBottomright, Margin, mOutlineRadius.mBottom, eCSSType_Value, nsnull)
CSS_PROP_BACKENDONLY(azimuth, azimuth, Azimuth, Aural, mAzimuth, eCSSType_Value, kAzimuthKTable)
CSS_PROP_SHORTHAND(background, background, Background)
CSS_PROP_BACKGROUND(background-attachment, background_attachment, BackgroundAttachment, Color, mBackAttachment, eCSSType_Value, kBackgroundAttachmentKTable)
CSS_PROP_BACKGROUND(-moz-background-clip, _moz_background_clip, MozBackgroundClip, Color, mBackClip, eCSSType_Value, kBackgroundClipKTable)
CSS_PROP_BACKGROUND(background-color, background_color, BackgroundColor, Color, mBackColor, eCSSType_Value, kBackgroundColorKTable)
CSS_PROP_BACKGROUND(background-image, background_image, BackgroundImage, Color, mBackImage, eCSSType_Value, nsnull)
/* RetroZilla (card 036) */
CSS_PROP_BACKGROUND(background-size, background_size, BackgroundSize, Color, mBackSize, eCSSType_Value, nsnull)
CSS_PROP_BACKGROUND(-moz-background-inline-policy, _moz_background_inline_policy, MozBackgroundInlinePolicy, Color, mBackInlinePolicy, eCSSType_Value, kBackgroundInlinePolicyKTable)
CSS_PROP_BACKGROUND(-moz-background-origin, _moz_background_origin, MozBackgroundOrigin, Color, mBackOrigin, eCSSType_Value, kBackgroundOriginKTable)
CSS_PROP_SHORTHAND(background-position, background_position, BackgroundPosition)
CSS_PROP_BACKGROUND(background-repeat, background_repeat, BackgroundRepeat, Color, mBackRepeat, eCSSType_Value, kBackgroundRepeatKTable)
#ifndef CSS_PROP_LIST_EXCLUDE_INTERNAL
CSS_PROP_BACKGROUND(-x-background-x-position, background_x_position, BackgroundXPosition, Color, mBackPositionX, eCSSType_Value, kBackgroundXPositionKTable) // XXX bug 3935
CSS_PROP_BACKGROUND(-x-background-y-position, background_y_position, BackgroundYPosition, Color, mBackPositionY, eCSSType_Value, kBackgroundYPositionKTable) // XXX bug 3935
#endif /* !defined (CSS_PROP_LIST_EXCLUDE_INTERNAL) */
CSS_PROP_DISPLAY(-moz-binding, binding, MozBinding, Display, mBinding, eCSSType_Value, nsnull) // XXX bug 3935
CSS_PROP_SHORTHAND(border, border, Border)
CSS_PROP_SHORTHAND(border-bottom, border_bottom, BorderBottom)
CSS_PROP_BORDER(border-bottom-color, border_bottom_color, BorderBottomColor, Margin, mBorderColor.mBottom, eCSSType_Value, kBorderColorKTable)
CSS_PROP_BORDER(-moz-border-bottom-colors, border_bottom_colors, MozBorderBottomColors, Margin, mBorderColors.mBottom, eCSSType_ValueList, nsnull)
CSS_PROP_BORDER(border-bottom-style, border_bottom_style, BorderBottomStyle, Margin, mBorderStyle.mBottom, eCSSType_Value, kBorderStyleKTable)  // on/off will need reflow
CSS_PROP_BORDER(border-bottom-width, border_bottom_width, BorderBottomWidth, Margin, mBorderWidth.mBottom, eCSSType_Value, kBorderWidthKTable)
CSS_PROP_TABLEBORDER(border-collapse, border_collapse, BorderCollapse, Table, mBorderCollapse, eCSSType_Value, kBorderCollapseKTable)
CSS_PROP_SHORTHAND(border-color, border_color, BorderColor)
CSS_PROP_SHORTHAND(border-left, border_left, BorderLeft)
CSS_PROP_BORDER(border-left-color, border_left_color, BorderLeftColor, Margin, mBorderColor.mLeft, eCSSType_Value, kBorderColorKTable)
CSS_PROP_BORDER(-moz-border-left-colors, border_left_colors, MozBorderLeftColors, Margin, mBorderColors.mLeft, eCSSType_ValueList, nsnull)
CSS_PROP_BORDER(border-left-style, border_left_style, BorderLeftStyle, Margin, mBorderStyle.mLeft, eCSSType_Value, kBorderStyleKTable)  // on/off will need reflow
CSS_PROP_BORDER(border-left-width, border_left_width, BorderLeftWidth, Margin, mBorderWidth.mLeft, eCSSType_Value, kBorderWidthKTable)
CSS_PROP_SHORTHAND(border-right, border_right, BorderRight)
CSS_PROP_BORDER(border-right-color, border_right_color, BorderRightColor, Margin, mBorderColor.mRight, eCSSType_Value, kBorderColorKTable)
CSS_PROP_BORDER(-moz-border-right-colors, border_right_colors, MozBorderRightColors, Margin, mBorderColors.mRight, eCSSType_ValueList, nsnull)
CSS_PROP_BORDER(border-right-style, border_right_style, BorderRightStyle, Margin, mBorderStyle.mRight, eCSSType_Value, kBorderStyleKTable)  // on/off will need reflow
CSS_PROP_BORDER(border-right-width, border_right_width, BorderRightWidth, Margin, mBorderWidth.mRight, eCSSType_Value, kBorderWidthKTable)
CSS_PROP_TABLEBORDER(border-spacing, border_spacing, BorderSpacing, Table, mBorderSpacing, eCSSType_ValuePair, nsnull) // XXX bug 3935
CSS_PROP_SHORTHAND(border-style, border_style, BorderStyle)  // on/off will need reflow
CSS_PROP_SHORTHAND(border-top, border_top, BorderTop)
CSS_PROP_BORDER(border-top-color, border_top_color, BorderTopColor, Margin, mBorderColor.mTop, eCSSType_Value, kBorderColorKTable)
CSS_PROP_BORDER(-moz-border-top-colors, border_top_colors, MozBorderTopColors, Margin, mBorderColors.mTop, eCSSType_ValueList, nsnull)
CSS_PROP_BORDER(border-top-style, border_top_style, BorderTopStyle, Margin, mBorderStyle.mTop, eCSSType_Value, kBorderStyleKTable)  // on/off will need reflow
CSS_PROP_BORDER(border-top-width, border_top_width, BorderTopWidth, Margin, mBorderWidth.mTop, eCSSType_Value, kBorderWidthKTable)
CSS_PROP_SHORTHAND(border-width, border_width, BorderWidth)
CSS_PROP_POSITION(bottom, bottom, Bottom, Position, mOffset.mBottom, eCSSType_Value, nsnull)
CSS_PROP_POSITION(-moz-box-sizing, box_sizing, MozBoxSizing, Position, mBoxSizing, eCSSType_Value, kBoxSizingKTable) // XXX bug 3935
CSS_PROP_TABLEBORDER(caption-side, caption_side, CaptionSide, Table, mCaptionSide, eCSSType_Value, kCaptionSideKTable)
CSS_PROP_DISPLAY(clear, clear, Clear, Display, mClear, eCSSType_Value, kClearKTable)
CSS_PROP_DISPLAY(clip, clip, Clip, Display, mClip, eCSSType_Rect, nsnull)
CSS_PROP_COLOR(color, color, Color, Color, mColor, eCSSType_Value, nsnull)
CSS_PROP_COLUMN(-moz-column-count, _moz_column_count, MozColumnCount, Column, mColumnCount, eCSSType_Value, nsnull)
CSS_PROP_COLUMN(-moz-column-width, _moz_column_width, MozColumnWidth, Column, mColumnWidth, eCSSType_Value, nsnull)
CSS_PROP_COLUMN(-moz-column-gap, _moz_column_gap, MozColumnGap, Column, mColumnGap, eCSSType_Value, nsnull)
CSS_PROP_CONTENT(content, content, Content, Content, mContent, eCSSType_ValueList, kContentKTable)
CSS_PROP_CONTENT(counter-increment, counter_increment, CounterIncrement, Content, mCounterIncrement, eCSSType_CounterData, nsnull) // XXX bug 137285
CSS_PROP_CONTENT(counter-reset, counter_reset, CounterReset, Content, mCounterReset, eCSSType_CounterData, nsnull) // XXX bug 137285
CSS_PROP_SHORTHAND(cue, cue, Cue)
CSS_PROP_BACKENDONLY(cue-after, cue_after, CueAfter, Aural, mCueAfter, eCSSType_Value, nsnull)
CSS_PROP_BACKENDONLY(cue-before, cue_before, CueBefore, Aural, mCueBefore, eCSSType_Value, nsnull)
CSS_PROP_USERINTERFACE(cursor, cursor, Cursor, UserInterface, mCursor, eCSSType_ValueList, kCursorKTable)
CSS_PROP_VISIBILITY(direction, direction, Direction, Display, mDirection, eCSSType_Value, kDirectionKTable)
CSS_PROP_DISPLAY(display, display, Display, Display, mDisplay, eCSSType_Value, kDisplayKTable)
CSS_PROP_BACKENDONLY(elevation, elevation, Elevation, Aural, mElevation, eCSSType_Value, kElevationKTable)
CSS_PROP_TABLEBORDER(empty-cells, empty_cells, EmptyCells, Table, mEmptyCells, eCSSType_Value, kEmptyCellsKTable)
CSS_PROP_DISPLAY(float, float, CssFloat, Display, mFloat, eCSSType_Value, kFloatKTable)
CSS_PROP_BORDER(-moz-float-edge, float_edge, MozFloatEdge, Margin, mFloatEdge, eCSSType_Value, kFloatEdgeKTable) // XXX bug 3935
CSS_PROP_SHORTHAND(font, font, Font)
CSS_PROP_FONT(font-family, font_family, FontFamily, Font, mFamily, eCSSType_Value, kFontKTable)
CSS_PROP_FONT(font-size, font_size, FontSize, Font, mSize, eCSSType_Value, kFontSizeKTable)
CSS_PROP_FONT(font-size-adjust, font_size_adjust, FontSizeAdjust, Font, mSizeAdjust, eCSSType_Value, nsnull)
CSS_PROP_BACKENDONLY(font-stretch, font_stretch, FontStretch, Font, mStretch, eCSSType_Value, kFontStretchKTable)
CSS_PROP_FONT(font-style, font_style, FontStyle, Font, mStyle, eCSSType_Value, kFontStyleKTable)
CSS_PROP_FONT(font-variant, font_variant, FontVariant, Font, mVariant, eCSSType_Value, kFontVariantKTable)
CSS_PROP_FONT(font-weight, font_weight, FontWeight, Font, mWeight, eCSSType_Value, kFontWeightKTable)
CSS_PROP_UIRESET(-moz-force-broken-image-icon, force_broken_image_icon, MozForceBrokenImageIcon, UserInterface, mForceBrokenImageIcon, eCSSType_Value, nsnull) // bug 58646
CSS_PROP_POSITION(height, height, Height, Position, mHeight, eCSSType_Value, nsCSSProps::kIntrinsicSizeKTable)
CSS_PROP_LIST(-moz-image-region, image_region, MozImageRegion, List, mImageRegion, eCSSType_Rect, nsnull)
CSS_PROP_POSITION(left, left, Left, Position, mOffset.mLeft, eCSSType_Value, nsnull)
CSS_PROP_TEXT(letter-spacing, letter_spacing, LetterSpacing, Text, mLetterSpacing, eCSSType_Value, nsnull)
CSS_PROP_TEXT(line-height, line_height, LineHeight, Text, mLineHeight, eCSSType_Value, nsnull)
CSS_PROP_SHORTHAND(list-style, list_style, ListStyle)
CSS_PROP_LIST(list-style-image, list_style_image, ListStyleImage, List, mImage, eCSSType_Value, nsnull)
CSS_PROP_LIST(list-style-position, list_style_position, ListStylePosition, List, mPosition, eCSSType_Value, kListStylePositionKTable)
CSS_PROP_LIST(list-style-type, list_style_type, ListStyleType, List, mType, eCSSType_Value, kListStyleKTable)
CSS_PROP_SHORTHAND(margin, margin, Margin)
CSS_PROP_MARGIN(margin-bottom, margin_bottom, MarginBottom, Margin, mMargin.mBottom, eCSSType_Value, nsnull)
CSS_PROP_SHORTHAND(-moz-margin-end, margin_end, MozMarginEnd)
#ifndef CSS_PROP_LIST_EXCLUDE_INTERNAL
CSS_PROP_MARGIN(margin-end-value, margin_end_value, X, Margin, mMarginEnd, eCSSType_Value, nsnull)
#endif
CSS_PROP_SHORTHAND(margin-left, margin_left, MarginLeft)
#ifndef CSS_PROP_LIST_EXCLUDE_INTERNAL
CSS_PROP_MARGIN(margin-left-value, margin_left_value, X, Margin, mMargin.mLeft, eCSSType_Value, nsnull)
CSS_PROP_MARGIN(margin-left-ltr-source, margin_left_ltr_source, X, Margin, mMarginLeftLTRSource, eCSSType_Value, kBoxPropSourceKTable)
CSS_PROP_MARGIN(margin-left-rtl-source, margin_left_rtl_source, X, Margin, mMarginLeftRTLSource, eCSSType_Value, kBoxPropSourceKTable)
#endif
CSS_PROP_SHORTHAND(margin-right, margin_right, MarginRight)
#ifndef CSS_PROP_LIST_EXCLUDE_INTERNAL
CSS_PROP_MARGIN(margin-right-value, margin_right_value, X, Margin, mMargin.mRight, eCSSType_Value, nsnull)
CSS_PROP_MARGIN(margin-right-ltr-source, margin_right_ltr_source, X, Margin, mMarginRightLTRSource, eCSSType_Value, kBoxPropSourceKTable)
CSS_PROP_MARGIN(margin-right-rtl-source, margin_right_rtl_source, X, Margin, mMarginRightRTLSource, eCSSType_Value, kBoxPropSourceKTable)
#endif
CSS_PROP_SHORTHAND(-moz-margin-start, margin_start, MozMarginStart)
#ifndef CSS_PROP_LIST_EXCLUDE_INTERNAL
CSS_PROP_MARGIN(margin-start-value, margin_start_value, X, Margin, mMarginStart, eCSSType_Value, nsnull)
#endif
CSS_PROP_MARGIN(margin-top, margin_top, MarginTop, Margin, mMargin.mTop, eCSSType_Value, nsnull)
CSS_PROP_CONTENT(marker-offset, marker_offset, MarkerOffset, Content, mMarkerOffset, eCSSType_Value, nsnull)
CSS_PROP_BACKENDONLY(marks, marks, Marks, Page, mMarks, eCSSType_Value, kPageMarksKTable)
CSS_PROP_POSITION(max-height, max_height, MaxHeight, Position, mMaxHeight, eCSSType_Value, nsCSSProps::kIntrinsicSizeKTable)
CSS_PROP_POSITION(max-width, max_width, MaxWidth, Position, mMaxWidth, eCSSType_Value, nsCSSProps::kIntrinsicSizeKTable)
CSS_PROP_POSITION(min-height, min_height, MinHeight, Position, mMinHeight, eCSSType_Value, nsCSSProps::kIntrinsicSizeKTable)
CSS_PROP_POSITION(min-width, min_width, MinWidth, Position, mMinWidth, eCSSType_Value, nsCSSProps::kIntrinsicSizeKTable)
CSS_PROP_DISPLAY(opacity, opacity, Opacity, Display, mOpacity, eCSSType_Value, nsnull) // XXX bug 3935
CSS_PROP_BACKENDONLY(orphans, orphans, Orphans, Breaks, mOrphans, eCSSType_Value, nsnull)
CSS_PROP_SHORTHAND(outline, outline, Outline)
CSS_PROP_OUTLINE(outline-color, outline_color, OutlineColor, Margin, mOutlineColor, eCSSType_Value, kOutlineColorKTable)
CSS_PROP_OUTLINE(outline-style, outline_style, OutlineStyle, Margin, mOutlineStyle, eCSSType_Value, kBorderStyleKTable)
CSS_PROP_OUTLINE(outline-width, outline_width, OutlineWidth, Margin, mOutlineWidth, eCSSType_Value, kBorderWidthKTable)
CSS_PROP_OUTLINE(outline-offset, outline_offset, OutlineOffset, Margin, mOutlineOffset, eCSSType_Value, nsnull)
CSS_PROP_SHORTHAND(overflow, overflow, Overflow)
CSS_PROP_DISPLAY(overflow-x, overflow_x, OverflowX, Display, mOverflowX, eCSSType_Value, kOverflowSubKTable)
CSS_PROP_DISPLAY(overflow-y, overflow_y, OverflowY, Display, mOverflowY, eCSSType_Value, kOverflowSubKTable)
CSS_PROP_SHORTHAND(padding, padding, Padding)
CSS_PROP_PADDING(padding-bottom, padding_bottom, PaddingBottom, Margin, mPadding.mBottom, eCSSType_Value, nsnull)
CSS_PROP_SHORTHAND(-moz-padding-end, padding_end, MozPaddingEnd)
#ifndef CSS_PROP_LIST_EXCLUDE_INTERNAL
CSS_PROP_PADDING(padding-end-value, padding_end_value, X, Margin, mPaddingEnd, eCSSType_Value, nsnull)
#endif
CSS_PROP_SHORTHAND(padding-left, padding_left, PaddingLeft)
#ifndef CSS_PROP_LIST_EXCLUDE_INTERNAL
CSS_PROP_PADDING(padding-left-value, padding_left_value, X, Margin, mPadding.mLeft, eCSSType_Value, nsnull)
CSS_PROP_PADDING(padding-left-ltr-source, padding_left_ltr_source, X, Margin, mPaddingLeftLTRSource, eCSSType_Value, kBoxPropSourceKTable)
CSS_PROP_PADDING(padding-left-rtl-source, padding_left_rtl_source, X, Margin, mPaddingLeftRTLSource, eCSSType_Value, kBoxPropSourceKTable)
#endif
CSS_PROP_SHORTHAND(padding-right, padding_right, PaddingRight)
#ifndef CSS_PROP_LIST_EXCLUDE_INTERNAL
CSS_PROP_PADDING(padding-right-value, padding_right_value, X, Margin, mPadding.mRight, eCSSType_Value, nsnull)
CSS_PROP_PADDING(padding-right-ltr-source, padding_right_ltr_source, X, Margin, mPaddingRightLTRSource, eCSSType_Value, kBoxPropSourceKTable)
CSS_PROP_PADDING(padding-right-rtl-source, padding_right_rtl_source, X, Margin, mPaddingRightRTLSource, eCSSType_Value, kBoxPropSourceKTable)
#endif
CSS_PROP_SHORTHAND(-moz-padding-start, padding_start, MozPaddingStart)
#ifndef CSS_PROP_LIST_EXCLUDE_INTERNAL
CSS_PROP_PADDING(padding-start-value, padding_start_value, X, Margin, mPaddingStart, eCSSType_Value, nsnull)
#endif
CSS_PROP_PADDING(padding-top, padding_top, PaddingTop, Margin, mPadding.mTop, eCSSType_Value, nsnull)
CSS_PROP_BACKENDONLY(page, page, Page, Breaks, mPage, eCSSType_Value, nsnull)
CSS_PROP_DISPLAY(page-break-after, page_break_after, PageBreakAfter, Display, mBreakAfter, eCSSType_Value, kPageBreakKTable) // temp fix for bug 24000
CSS_PROP_DISPLAY(page-break-before, page_break_before, PageBreakBefore, Display, mBreakBefore, eCSSType_Value, kPageBreakKTable) // temp fix for bug 24000
CSS_PROP_BACKENDONLY(page-break-inside, page_break_inside, PageBreakInside, Breaks, mPageBreakInside, eCSSType_Value, kPageBreakInsideKTable)
CSS_PROP_SHORTHAND(pause, pause, Pause)
CSS_PROP_BACKENDONLY(pause-after, pause_after, PauseAfter, Aural, mPauseAfter, eCSSType_Value, nsnull)
CSS_PROP_BACKENDONLY(pause-before, pause_before, PauseBefore, Aural, mPauseBefore, eCSSType_Value, nsnull)
CSS_PROP_BACKENDONLY(pitch, pitch, Pitch, Aural, mPitch, eCSSType_Value, kPitchKTable)
CSS_PROP_BACKENDONLY(pitch-range, pitch_range, PitchRange, Aural, mPitchRange, eCSSType_Value, nsnull)
CSS_PROP_DISPLAY(position, position, Position, Display, mPosition, eCSSType_Value, kPositionKTable)
CSS_PROP_QUOTES(quotes, quotes, Quotes, Content, mQuotes, eCSSType_Quotes, nsnull)
CSS_PROP_BACKENDONLY(richness, richness, Richness, Aural, mRichness, eCSSType_Value, nsnull)
CSS_PROP_POSITION(right, right, Right, Position, mOffset.mRight, eCSSType_Value, nsnull)
CSS_PROP_BACKENDONLY(size, size, Size, Page, mSize, eCSSType_ValuePair, kPageSizeKTable)
CSS_PROP_BACKENDONLY(speak, speak, Speak, Aural, mSpeak, eCSSType_Value, kSpeakKTable)
CSS_PROP_BACKENDONLY(speak-header, speak_header, SpeakHeader, Aural, mSpeakHeader, eCSSType_Value, kSpeakHeaderKTable)
CSS_PROP_BACKENDONLY(speak-numeral, speak_numeral, SpeakNumeral, Aural, mSpeakNumeral, eCSSType_Value, kSpeakNumeralKTable)
CSS_PROP_BACKENDONLY(speak-punctuation, speak_punctuation, SpeakPunctuation, Aural, mSpeakPunctuation, eCSSType_Value, kSpeakPunctuationKTable)
CSS_PROP_BACKENDONLY(speech-rate, speech_rate, SpeechRate, Aural, mSpeechRate, eCSSType_Value, kSpeechRateKTable)
CSS_PROP_BACKENDONLY(stress, stress, Stress, Aural, mStress, eCSSType_Value, nsnull)
CSS_PROP_TABLE(table-layout, table_layout, TableLayout, Table, mLayout, eCSSType_Value, kTableLayoutKTable)
CSS_PROP_TEXT(text-align, text_align, TextAlign, Text, mTextAlign, eCSSType_Value, kTextAlignKTable)
CSS_PROP_TEXTRESET(text-decoration, text_decoration, TextDecoration, Text, mDecoration, eCSSType_Value, kTextDecorationKTable)
CSS_PROP_TEXT(text-indent, text_indent, TextIndent, Text, mTextIndent, eCSSType_Value, nsnull)
CSS_PROP_TEXT(text-shadow, text_shadow, TextShadow, Text, mTextShadow, eCSSType_Shadow, nsnull)
CSS_PROP_TEXT(text-transform, text_transform, TextTransform, Text, mTextTransform, eCSSType_Value, kTextTransformKTable)
CSS_PROP_POSITION(top, top, Top, Position, mOffset.mTop, eCSSType_Value, nsnull)
CSS_PROP_TEXTRESET(unicode-bidi, unicode_bidi, UnicodeBidi, Text, mUnicodeBidi, eCSSType_Value, kUnicodeBidiKTable)
CSS_PROP_USERINTERFACE(-moz-user-focus, user_focus, MozUserFocus, UserInterface, mUserFocus, eCSSType_Value, kUserFocusKTable) // XXX bug 3935
CSS_PROP_USERINTERFACE(-moz-user-input, user_input, MozUserInput, UserInterface, mUserInput, eCSSType_Value, kUserInputKTable) // XXX ??? // XXX bug 3935
CSS_PROP_USERINTERFACE(-moz-user-modify, user_modify, MozUserModify, UserInterface, mUserModify, eCSSType_Value, kUserModifyKTable) // XXX bug 3935
CSS_PROP_UIRESET(-moz-user-select, user_select, MozUserSelect, UserInterface, mUserSelect, eCSSType_Value, kUserSelectKTable) // XXX bug 3935
CSS_PROP_TEXTRESET(vertical-align, vertical_align, VerticalAlign, Text, mVerticalAlign, eCSSType_Value, kVerticalAlignKTable)
CSS_PROP_VISIBILITY(visibility, visibility, Visibility, Display, mVisibility, eCSSType_Value, kVisibilityKTable)  // reflow for collapse
CSS_PROP_BACKENDONLY(voice-family, voice_family, VoiceFamily, Aural, mVoiceFamily, eCSSType_Value, nsnull)
CSS_PROP_BACKENDONLY(volume, volume, Volume, Aural, mVolume, eCSSType_Value, kVolumeKTable)
CSS_PROP_TEXT(white-space, white_space, WhiteSpace, Text, mWhiteSpace, eCSSType_Value, kWhitespaceKTable)
CSS_PROP_BACKENDONLY(widows, widows, Widows, Breaks, mWidows, eCSSType_Value, nsnull)
CSS_PROP_POSITION(width, width, Width, Position, mWidth, eCSSType_Value, nsCSSProps::kIntrinsicSizeKTable)
CSS_PROP_TEXT(word-spacing, word_spacing, WordSpacing, Text, mWordSpacing, eCSSType_Value, nsnull)
CSS_PROP_POSITION(z-index, z_index, ZIndex, Position, mZIndex, eCSSType_Value, nsnull)
/* RetroZilla: CSS Grid properties (Wave 4, card 030). Values are stored as
   nsCSSValue (eCSSUnit_Array for track/line/gap lists) so Wave 5 layout
   frames can consume them. */
CSS_PROP_POSITION(grid-template-columns, grid_template_columns, GridTemplateColumns, Position, mGridTemplateColumns, eCSSType_Value, nsnull)
CSS_PROP_POSITION(grid-template-rows, grid_template_rows, GridTemplateRows, Position, mGridTemplateRows, eCSSType_Value, nsnull)
CSS_PROP_POSITION(grid-column, grid_column, GridColumn, Position, mGridColumn, eCSSType_Value, nsnull)
CSS_PROP_POSITION(grid-row, grid_row, GridRow, Position, mGridRow, eCSSType_Value, nsnull)
/* RetroZilla: grid placement longhands (grid-column-start/end,
   grid-row-start/end).  Stored like grid-column/grid-row as nsCSSValue
   line values; nsGridContainerFrame combines them (falling back to the
   grid-column/grid-row shorthand values when a longhand is unset).
   Excluded from the CSS2 tearoff like the other internal grid props. */
#ifndef CSS_PROP_LIST_EXCLUDE_INTERNAL
CSS_PROP_POSITION(grid-column-start, grid_column_start, GridColumnStart, Position, mGridColumnStart, eCSSType_Value, nsnull)
CSS_PROP_POSITION(grid-column-end, grid_column_end, GridColumnEnd, Position, mGridColumnEnd, eCSSType_Value, nsnull)
CSS_PROP_POSITION(grid-row-start, grid_row_start, GridRowStart, Position, mGridRowStart, eCSSType_Value, nsnull)
CSS_PROP_POSITION(grid-row-end, grid_row_end, GridRowEnd, Position, mGridRowEnd, eCSSType_Value, nsnull)
#endif /* !defined(CSS_PROP_LIST_EXCLUDE_INTERNAL) */
CSS_PROP_POSITION(grid-gap, grid_gap, GridGap, Position, mGridGap, eCSSType_Value, nsnull)
/* RetroZilla (card 145): CSS Grid named areas + grid-area placement +
   grid-template shorthand.  Values are stored as nsCSSValue (String for a
   named area, Array of row strings for grid-template-areas, Array for
   grid-area line lists) so the grid frame can consume them.  These have no
   nsIDOMCSS2Properties accessors, so they are excluded from the CSS2
   tearoff expansion (still parsed, cascaded, and reachable via
   getPropertyValue()/setProperty()). */
#ifndef CSS_PROP_LIST_EXCLUDE_INTERNAL
CSS_PROP_POSITION(grid-template-areas, grid_template_areas, GridTemplateAreas, Position, mGridTemplateAreas, eCSSType_Value, nsnull)
CSS_PROP_POSITION(grid-area, grid_area, GridArea, Position, mGridArea, eCSSType_Value, nsnull)
CSS_PROP_SHORTHAND(grid-template, grid_template, GridTemplate)
#endif /* !defined(CSS_PROP_LIST_EXCLUDE_INTERNAL) */
CSS_PROP_POSITION(gap, gap, Gap, Position, mGap, eCSSType_Value, nsnull)
CSS_PROP_POSITION(row-gap, row_gap, RowGap, Position, mRowGap, eCSSType_Value, nsnull)
CSS_PROP_POSITION(column-gap, column_gap, ColumnGap, Position, mColumnGap, eCSSType_Value, nsnull)
/* RetroZilla (card 034): aspect-ratio, stored as eCSSUnit_Array of 1-2 numbers */
CSS_PROP_POSITION(aspect-ratio, aspect_ratio, AspectRatio, Position, mAspectRatio, eCSSType_Value, nsnull)
/* RetroZilla (card 086): CSS Flexbox properties */
CSS_PROP_POSITION(flex-direction, flex_direction, FlexDirection, Position, mFlexDirection, eCSSType_Value, kFlexDirectionKTable)
CSS_PROP_POSITION(flex-wrap, flex_wrap, FlexWrap, Position, mFlexWrap, eCSSType_Value, kFlexWrapKTable)
CSS_PROP_SHORTHAND(flex-flow, flex_flow, FlexFlow)
CSS_PROP_POSITION(justify-content, justify_content, JustifyContent, Position, mJustifyContent, eCSSType_Value, kJustifyContentKTable)
CSS_PROP_POSITION(align-items, align_items, AlignItems, Position, mAlignItems, eCSSType_Value, kAlignItemsKTable)
CSS_PROP_POSITION(align-self, align_self, AlignSelf, Position, mAlignSelf, eCSSType_Value, kAlignSelfKTable)
CSS_PROP_POSITION(align-content, align_content, AlignContent, Position, mAlignContent, eCSSType_Value, kAlignContentKTable)
CSS_PROP_POSITION(flex-grow, flex_grow, FlexGrow, Position, mFlexGrow, eCSSType_Value, nsnull)
CSS_PROP_POSITION(flex-shrink, flex_shrink, FlexShrink, Position, mFlexShrink, eCSSType_Value, nsnull)
CSS_PROP_POSITION(flex-basis, flex_basis, FlexBasis, Position, mFlexBasis, eCSSType_Value, nsCSSProps::kIntrinsicSizeKTable)
CSS_PROP_SHORTHAND(flex, flex, Flex)
CSS_PROP_POSITION(order, order, Order, Position, mOrder, eCSSType_Value, nsnull)

/* RetroZilla (card 167): CSS Logical Properties.  All logical longhands are
   mapped to the physical LTR horizontal-tb longhand storage (the engine has
   no writing-mode-dependent layout, so inline-start == left, inline-end ==
   right, block-start == top, block-end == bottom).
   These are wrapped in CSS_PROP_LIST_EXCLUDE_INTERNAL because they have no
   nsIDOMCSS2Properties accessors; they are still parsed, cascaded, and
   reachable via getPropertyValue()/setProperty(). */
#ifndef CSS_PROP_LIST_EXCLUDE_INTERNAL
CSS_PROP_SHORTHAND(margin-inline-start, margin_inline_start, MarginInlineStart)
CSS_PROP_SHORTHAND(margin-inline-end, margin_inline_end, MarginInlineEnd)
CSS_PROP_MARGIN(margin-block-start, margin_block_start, MarginBlockStart, Margin, mMargin.mTop, eCSSType_Value, nsnull)
CSS_PROP_MARGIN(margin-block-end, margin_block_end, MarginBlockEnd, Margin, mMargin.mBottom, eCSSType_Value, nsnull)
CSS_PROP_SHORTHAND(margin-inline, margin_inline, MarginInline)
CSS_PROP_SHORTHAND(margin-block, margin_block, MarginBlock)
CSS_PROP_SHORTHAND(padding-inline-start, padding_inline_start, PaddingInlineStart)
CSS_PROP_SHORTHAND(padding-inline-end, padding_inline_end, PaddingInlineEnd)
CSS_PROP_PADDING(padding-block-start, padding_block_start, PaddingBlockStart, Margin, mPadding.mTop, eCSSType_Value, nsnull)
CSS_PROP_PADDING(padding-block-end, padding_block_end, PaddingBlockEnd, Margin, mPadding.mBottom, eCSSType_Value, nsnull)
CSS_PROP_SHORTHAND(padding-inline, padding_inline, PaddingInline)
CSS_PROP_SHORTHAND(padding-block, padding_block, PaddingBlock)
CSS_PROP_POSITION(inset-inline-start, inset_inline_start, InsetInlineStart, Position, mOffsetStart, eCSSType_Value, nsnull)
CSS_PROP_POSITION(inset-inline-end, inset_inline_end, InsetInlineEnd, Position, mOffsetEnd, eCSSType_Value, nsnull)
CSS_PROP_POSITION(inset-block-start, inset_block_start, InsetBlockStart, Position, mOffset.mTop, eCSSType_Value, nsnull)
CSS_PROP_POSITION(inset-block-end, inset_block_end, InsetBlockEnd, Position, mOffset.mBottom, eCSSType_Value, nsnull)
CSS_PROP_SHORTHAND(inset, inset, Inset)
CSS_PROP_SHORTHAND(inset-inline, inset_inline, InsetInline)
CSS_PROP_SHORTHAND(inset-block, inset_block, InsetBlock)
CSS_PROP_POSITION(inline-size, inline_size, InlineSize, Position, mWidth, eCSSType_Value, nsCSSProps::kIntrinsicSizeKTable)
CSS_PROP_POSITION(block-size, block_size, BlockSize, Position, mHeight, eCSSType_Value, nsCSSProps::kIntrinsicSizeKTable)
CSS_PROP_POSITION(min-inline-size, min_inline_size, MinInlineSize, Position, mMinWidth, eCSSType_Value, nsCSSProps::kIntrinsicSizeKTable)
CSS_PROP_POSITION(max-inline-size, max_inline_size, MaxInlineSize, Position, mMaxWidth, eCSSType_Value, nsCSSProps::kIntrinsicSizeKTable)
CSS_PROP_POSITION(min-block-size, min_block_size, MinBlockSize, Position, mMinHeight, eCSSType_Value, nsCSSProps::kIntrinsicSizeKTable)
CSS_PROP_POSITION(max-block-size, max_block_size, MaxBlockSize, Position, mMaxHeight, eCSSType_Value, nsCSSProps::kIntrinsicSizeKTable)
/* RetroZilla (card 167): logical border shorthands expanding to physical sides */
CSS_PROP_SHORTHAND(border-inline-start, border_inline_start, BorderInlineStart)
CSS_PROP_SHORTHAND(border-inline-end, border_inline_end, BorderInlineEnd)
CSS_PROP_SHORTHAND(border-block-start, border_block_start, BorderBlockStart)
CSS_PROP_SHORTHAND(border-block-end, border_block_end, BorderBlockEnd)
CSS_PROP_SHORTHAND(border-inline, border_inline, BorderInline)
CSS_PROP_SHORTHAND(border-block, border_block, BorderBlock)
/* RetroZilla (card 167): Box Alignment place-* shorthands.  justify-items /
   justify-self are aliased to justify-content in nsCSSProps.cpp (gAliases),
   since the engine has a single justify-* storage slot. */
CSS_PROP_SHORTHAND(place-items, place_items, PlaceItems)
CSS_PROP_SHORTHAND(place-content, place_content, PlaceContent)
CSS_PROP_SHORTHAND(place-self, place_self, PlaceSelf)
#endif /* !defined(CSS_PROP_LIST_EXCLUDE_INTERNAL) */

CSS_PROP_XUL(-moz-box-align, box_align, MozBoxAlign, XUL, mBoxAlign, eCSSType_Value, kBoxAlignKTable) // XXX bug 3935
CSS_PROP_XUL(-moz-box-direction, box_direction, MozBoxDirection, XUL, mBoxDirection, eCSSType_Value, kBoxDirectionKTable) // XXX bug 3935
CSS_PROP_XUL(-moz-box-flex, box_flex, MozBoxFlex, XUL, mBoxFlex, eCSSType_Value, nsnull) // XXX bug 3935
CSS_PROP_XUL(-moz-box-orient, box_orient, MozBoxOrient, XUL, mBoxOrient, eCSSType_Value, kBoxOrientKTable) // XXX bug 3935
CSS_PROP_XUL(-moz-box-pack, box_pack, MozBoxPack, XUL, mBoxPack, eCSSType_Value, kBoxPackKTable) // XXX bug 3935
CSS_PROP_XUL(-moz-box-ordinal-group, box_ordinal_group, MozBoxOrdinalGroup, XUL, mBoxOrdinal, eCSSType_Value, nsnull)

#ifdef MOZ_SVG
// XXX treat SVG's CSS Properties as internal for now.
// Do we want to create an nsIDOMSVGCSS2Properties interface?
#ifndef CSS_PROP_LIST_EXCLUDE_INTERNAL
CSS_PROP_SVGRESET(clip-path, clip_path, ClipPath, SVG, mClipPath, eCSSType_Value, nsnull)
CSS_PROP_SVG(clip-rule, clip_rule, ClipRule, SVG, mClipRule, eCSSType_Value, kFillRuleKTable)
CSS_PROP_SVGRESET(dominant-baseline, dominant_baseline, DominantBaseline, SVG, mDominantBaseline, eCSSType_Value, kDominantBaselineKTable)
CSS_PROP_SVG(fill, fill, Fill, SVG, mFill, eCSSType_Value, nsnull)
CSS_PROP_SVG(fill-opacity, fill_opacity, FillOpacity, SVG, mFillOpacity, eCSSType_Value, nsnull)
CSS_PROP_SVG(fill-rule, fill_rule, FillRule, SVG, mFillRule, eCSSType_Value, kFillRuleKTable)
CSS_PROP_SHORTHAND(marker, marker, Marker)
CSS_PROP_SVG(marker-end, marker_end, MarkerEnd, SVG, mMarkerEnd, eCSSType_Value, nsnull)
CSS_PROP_SVG(marker-mid, marker_mid, MarkerMid, SVG, mMarkerMid, eCSSType_Value, nsnull)
CSS_PROP_SVG(marker-start, marker_start, MarkerStart, SVG, mMarkerStart, eCSSType_Value, nsnull)
CSS_PROP_SVG(pointer-events, pointer_events, PointerEvents, SVG, mPointerEvents, eCSSType_Value, kPointerEventsKTable)
CSS_PROP_SVG(shape-rendering, shape_rendering, ShapeRendering, SVG, mShapeRendering, eCSSType_Value, kShapeRenderingKTable)
CSS_PROP_SVGRESET(stop-color, stop_color, StopColor, SVG, mStopColor, eCSSType_Value, nsnull)
CSS_PROP_SVGRESET(stop-opacity, stop_opacity, StopOpacity, SVG, mStopOpacity, eCSSType_Value, nsnull)
CSS_PROP_SVG(stroke, stroke, Stroke, SVG, mStroke, eCSSType_Value, nsnull)
CSS_PROP_SVG(stroke-dasharray, stroke_dasharray, StrokeDasharray, SVG, mStrokeDasharray, eCSSType_ValueList, nsnull)
CSS_PROP_SVG(stroke-dashoffset, stroke_dashoffset, StrokeDashoffset, SVG, mStrokeDashoffset, eCSSType_Value, nsnull)
CSS_PROP_SVG(stroke-linecap, stroke_linecap, StrokeLinecap, SVG, mStrokeLinecap, eCSSType_Value, kStrokeLinecapKTable)
CSS_PROP_SVG(stroke-linejoin, stroke_linejoin, StrokeLinejoin, SVG, mStrokeLinejoin, eCSSType_Value, kStrokeLinejoinKTable)
CSS_PROP_SVG(stroke-miterlimit, stroke_miterlimit, StrokeMiterlimit, SVG, mStrokeMiterlimit, eCSSType_Value, nsnull)
CSS_PROP_SVG(stroke-opacity, stroke_opacity, StrokeOpacity, SVG, mStrokeOpacity, eCSSType_Value, nsnull)
CSS_PROP_SVG(stroke-width, stroke_width, StrokeWidth, SVG, mStrokeWidth, eCSSType_Value, nsnull)
CSS_PROP_SVG(text-anchor, text_anchor, TextAnchor, SVG, mTextAnchor, eCSSType_Value, kTextAnchorKTable)
CSS_PROP_SVG(text-rendering, text_rendering, TextRendering, SVG, mTextRendering, eCSSType_Value, kTextRenderingKTable)
#endif /* !defined (CSS_PROP_LIST_EXCLUDE_INTERNAL) */
#endif

/* RetroZilla (card 169): CSS mask-image / mask-size / mask-repeat /
   mask-position / mask shorthand.  Appended at the END of the list so that
   no existing eCSSProperty_* enum value shifts (a partially rebuilt tree
   keeps all pre-existing properties working).  No new nsRuleData members are
   available in this card's file lane, so the mask values ride in the spare
   tail slots of nsRuleDataPosition (the flex slots); nsRuleNode::
   GetBackgroundData aliases the Color and Position rule-data pointers onto
   one stack object so the values cascade and compute into nsStyleBackground.
   The -webkit-mask* names are aliases in nsCSSProps.cpp gAliases.  Excluded
   from the DOM IDL like the other internal-only entries. */
#ifndef CSS_PROP_LIST_EXCLUDE_INTERNAL
CSS_PROP_SHORTHAND(mask, mask, Mask)
CSS_PROP_BACKGROUND(mask-image, mask_image, MaskImage, Position, mFlexGrow, eCSSType_Value, nsnull)
CSS_PROP_BACKGROUND(mask-size, mask_size, MaskSize, Position, mFlexShrink, eCSSType_Value, kMaskSizeKTable)
CSS_PROP_BACKGROUND(mask-repeat, mask_repeat, MaskRepeat, Position, mFlexBasis, eCSSType_Value, kBackgroundRepeatKTable)
CSS_PROP_BACKGROUND(mask-position, mask_position, MaskPosition, Position, mOrder, eCSSType_Value, kMaskPositionKTable)
#endif /* !defined (CSS_PROP_LIST_EXCLUDE_INTERNAL) */

/* RetroZilla (card 170): individual transform properties (translate /
   rotate / scale) plus container-type / container-name / container.
   Appended at the END of the list so that no existing eCSSProperty_* enum
   value shifts (a partially rebuilt tree keeps all pre-existing properties
   working).  translate / rotate / scale carry the Display struct id so they
   cascade in the GetDisplayData walk, but ride in the tail slots of
   nsRuleDataPosition (the same trick as card 169's mask-* values, which only
   share those slots within a single declaration block).
   nsRuleNode::GetDisplayData aliases the Display and Position rule-data
   pointers onto one nsRuleDataPosition stack object, and ComputeDisplayData
   composes translate -> rotate -> scale ahead of 'transform' into
   nsStyleDisplay::mTransform.  container-type / container-name carry the
   Table struct id and ride in the otherwise-unused nsRuleDataTable tail
   slots (mSpan / mCols, previously only referenced by the NOT_CSS entries),
   so they cascade in the ordinary GetTableData walk with no aliasing.
   Excluded from the DOM IDL like the other internal-only entries. */
#ifndef CSS_PROP_LIST_EXCLUDE_INTERNAL
CSS_PROP_DISPLAY(translate, translate, Translate, Position, mFlexGrow, eCSSType_Value, nsnull)
CSS_PROP_DISPLAY(rotate, rotate, Rotate, Position, mFlexShrink, eCSSType_Value, nsnull)
CSS_PROP_DISPLAY(scale, scale, Scale, Position, mFlexBasis, eCSSType_Value, nsnull)
CSS_PROP_TABLE(container-type, container_type, ContainerType, Table, mSpan, eCSSType_Value, nsnull)
CSS_PROP_TABLE(container-name, container_name, ContainerName, Table, mCols, eCSSType_Value, nsnull)
CSS_PROP_SHORTHAND(container, container, Container)
#endif /* !defined (CSS_PROP_LIST_EXCLUDE_INTERNAL) */

/* RetroZilla (card 211): CSS box-shadow, word-break, overflow-wrap
   (word-wrap is aliased to overflow-wrap in nsCSSProps.cpp gAliases).
   Appended at the END of the list so existing eCSSProperty_* enums do not
   shift. */
#ifndef CSS_PROP_LIST_EXCLUDE_INTERNAL
CSS_PROP_BORDER(box-shadow, box_shadow, BoxShadow, Margin, mBoxShadow, eCSSType_Value, nsnull)
CSS_PROP_TEXT(word-break, word_break, WordBreak, Text, mWordBreak, eCSSType_Value, kWordBreakKTable)
CSS_PROP_TEXT(overflow-wrap, overflow_wrap, OverflowWrap, Text, mOverflowWrap, eCSSType_Value, kOverflowWrapKTable)
#endif /* !defined (CSS_PROP_LIST_EXCLUDE_INTERNAL) */

/* RetroZilla (card 213): -webkit-text-fill-color (background-clip and
   -webkit-background-clip are aliased to _moz_background_clip in
   nsCSSProps.cpp gAliases).  Appended at the END of the list so existing
   eCSSProperty_* enums do not shift. */
#ifndef CSS_PROP_LIST_EXCLUDE_INTERNAL
CSS_PROP_TEXT(-webkit-text-fill-color, _webkit_text_fill_color, WebkitTextFillColor, Text, mWebkitTextFillColor, eCSSType_Value, kBackgroundColorKTable)
#endif /* !defined (CSS_PROP_LIST_EXCLUDE_INTERNAL) */

/* RetroZilla (card 214): CSS filter (-webkit-filter is aliased to filter
   in nsCSSProps.cpp gAliases).  Appended at the END of the list so
   existing eCSSProperty_* enums do not shift. */
CSS_PROP_DISPLAY(filter, filter, Filter, Display, mFilter, eCSSType_Value, nsnull)

/* RetroZilla: CSS UI text-overflow (clip | ellipsis). Appended at the END
   of the list so existing eCSSProperty_* enums do not shift. */
#ifndef CSS_PROP_LIST_EXCLUDE_INTERNAL
CSS_PROP_TEXTRESET(text-overflow, text_overflow, TextOverflow, Text, mTextOverflow, eCSSType_Value, kTextOverflowKTable)
/* RetroZilla: -webkit-line-clamp (multi-line ellipsis clamp count).
   Appended at the END of the list so existing eCSSProperty_* enums do not
   shift. */
CSS_PROP_TEXTRESET(-webkit-line-clamp, _webkit_line_clamp, WebkitLineClamp, Text, mWebkitLineClamp, eCSSType_Value, nsnull)
/* RetroZilla: CSS Grid auto-flow, auto-tracks, and independent
   justify-items / justify-self. Appended at the END so existing
   eCSSProperty_* enums do not shift. */
CSS_PROP_POSITION(justify-items, justify_items, JustifyItems, Position, mJustifyItems, eCSSType_Value, kJustifyItemsKTable)
CSS_PROP_POSITION(justify-self, justify_self, JustifySelf, Position, mJustifySelf, eCSSType_Value, kJustifySelfKTable)
CSS_PROP_POSITION(grid-auto-flow, grid_auto_flow, GridAutoFlow, Position, mGridAutoFlow, eCSSType_Value, nsnull)
CSS_PROP_POSITION(grid-auto-rows, grid_auto_rows, GridAutoRows, Position, mGridAutoRows, eCSSType_Value, nsnull)
CSS_PROP_POSITION(grid-auto-columns, grid_auto_columns, GridAutoColumns, Position, mGridAutoColumns, eCSSType_Value, nsnull)
CSS_PROP_SHORTHAND(all, all, All)
CSS_PROP_SHORTHAND(columns, columns, Columns)
#endif /* !defined (CSS_PROP_LIST_EXCLUDE_INTERNAL) */

/* CSS Animations & Transitions: appended at the END so existing
   eCSSProperty_* enums do not shift. Exposed on nsIDOMCSS2Properties. */
CSS_PROP_DISPLAY(animation-name, animation_name, AnimationName, Display, mAnimationName, eCSSType_Value, nsnull)
CSS_PROP_DISPLAY(animation-duration, animation_duration, AnimationDuration, Display, mAnimationDuration, eCSSType_Value, nsnull)
CSS_PROP_DISPLAY(animation-timing-function, animation_timing_function, AnimationTimingFunction, Display, mAnimationTimingFunction, eCSSType_Value, kTimingFunctionKTable)
CSS_PROP_DISPLAY(animation-delay, animation_delay, AnimationDelay, Display, mAnimationDelay, eCSSType_Value, nsnull)
CSS_PROP_DISPLAY(animation-iteration-count, animation_iteration_count, AnimationIterationCount, Display, mAnimationIterationCount, eCSSType_Value, nsnull)
CSS_PROP_DISPLAY(animation-direction, animation_direction, AnimationDirection, Display, mAnimationDirection, eCSSType_Value, kAnimationDirectionKTable)
CSS_PROP_DISPLAY(animation-fill-mode, animation_fill_mode, AnimationFillMode, Display, mAnimationFillMode, eCSSType_Value, kAnimationFillModeKTable)
CSS_PROP_DISPLAY(animation-play-state, animation_play_state, AnimationPlayState, Display, mAnimationPlayState, eCSSType_Value, kAnimationPlayStateKTable)
CSS_PROP_SHORTHAND(animation, animation, Animation)
CSS_PROP_DISPLAY(transition-property, transition_property, TransitionProperty, Display, mTransitionProperty, eCSSType_Value, nsnull)
CSS_PROP_DISPLAY(transition-duration, transition_duration, TransitionDuration, Display, mTransitionDuration, eCSSType_Value, nsnull)
CSS_PROP_DISPLAY(transition-timing-function, transition_timing_function, TransitionTimingFunction, Display, mTransitionTimingFunction, eCSSType_Value, kTimingFunctionKTable)
CSS_PROP_DISPLAY(transition-delay, transition_delay, TransitionDelay, Display, mTransitionDelay, eCSSType_Value, nsnull)
CSS_PROP_SHORTHAND(transition, transition, Transition)

/* RetroZilla: RTL logical border longhands, mix-blend-mode, and border-image.
   Appended at the END so existing eCSSProperty_* enums do not shift. */
#ifndef CSS_PROP_LIST_EXCLUDE_INTERNAL
CSS_PROP_BORDER(border-inline-start-width, border_inline_start_width, BorderInlineStartWidth, Margin, mBorderStartWidth, eCSSType_Value, kBorderWidthKTable)
CSS_PROP_BORDER(border-inline-start-style, border_inline_start_style, BorderInlineStartStyle, Margin, mBorderStartStyle, eCSSType_Value, kBorderStyleKTable)
CSS_PROP_BORDER(border-inline-start-color, border_inline_start_color, BorderInlineStartColor, Margin, mBorderStartColor, eCSSType_Value, kBorderColorKTable)
CSS_PROP_BORDER(border-inline-end-width, border_inline_end_width, BorderInlineEndWidth, Margin, mBorderEndWidth, eCSSType_Value, kBorderWidthKTable)
CSS_PROP_BORDER(border-inline-end-style, border_inline_end_style, BorderInlineEndStyle, Margin, mBorderEndStyle, eCSSType_Value, kBorderStyleKTable)
CSS_PROP_BORDER(border-inline-end-color, border_inline_end_color, BorderInlineEndColor, Margin, mBorderEndColor, eCSSType_Value, kBorderColorKTable)
#endif /* !defined (CSS_PROP_LIST_EXCLUDE_INTERNAL) */
CSS_PROP_DISPLAY(mix-blend-mode, mix_blend_mode, MixBlendMode, Display, mMixBlendMode, eCSSType_Value, kMixBlendModeKTable)
#ifndef CSS_PROP_LIST_EXCLUDE_INTERNAL
CSS_PROP_BORDER(border-image-source, border_image_source, BorderImageSource, Margin, mBorderImageSource, eCSSType_Value, nsnull)
CSS_PROP_BORDER(border-image-slice, border_image_slice, BorderImageSlice, Margin, mBorderImageSlice, eCSSType_Value, nsnull)
CSS_PROP_BORDER(border-image-width, border_image_width, BorderImageWidth, Margin, mBorderImageWidth, eCSSType_Value, nsnull)
CSS_PROP_BORDER(border-image-outset, border_image_outset, BorderImageOutset, Margin, mBorderImageOutset, eCSSType_Value, nsnull)
CSS_PROP_BORDER(border-image-repeat, border_image_repeat, BorderImageRepeat, Margin, mBorderImageRepeat, eCSSType_Value, kBorderImageRepeatKTable)
CSS_PROP_SHORTHAND(border-image, border_image, BorderImage)
CSS_PROP_VISIBILITY(color-scheme, color_scheme, ColorScheme, Display, mColorScheme, eCSSType_Value, kColorSchemeKTable)
CSS_PROP_TEXTRESET(text-decoration-color, text_decoration_color, TextDecorationColor, Text, mTextDecorationColor, eCSSType_Value, kBackgroundColorKTable)
#endif /* !defined (CSS_PROP_LIST_EXCLUDE_INTERNAL) */

// Callers that want information on the properties that are in
// the style structs but not in the nsCSS* structs should define
// |CSS_PROP_INCLUDE_NOT_CSS|.  (Some of these are also in nsRuleData*,
// and a distinction might be needed at some point.)
// The first 3 parameters don't matter, but some compilers don't like
// empty arguments to macros.
#ifdef CSS_PROP_INCLUDE_NOT_CSS
CSS_PROP_VISIBILITY(X, X, X, Display, mLang, eCSSType_Value, nsnull)
CSS_PROP_TABLE(X, X, X, Table, mFrame, eCSSType_Value, nsnull)
CSS_PROP_TABLE(X, X, X, Table, mRules, eCSSType_Value, nsnull)
CSS_PROP_TABLE(X, X, X, Table, mCols, eCSSType_Value, nsnull)
CSS_PROP_TABLE(X, X, X, Table, mSpan, eCSSType_Value, nsnull)
#endif /* defined(CSS_PROP_INCLUDE_NOT_CSS) */

#ifdef USED_CSS_PROP

#undef USED_CSS_PROP
#undef CSS_PROP_FONT
#undef CSS_PROP_COLOR
#undef CSS_PROP_BACKGROUND
#undef CSS_PROP_LIST
#undef CSS_PROP_POSITION
#undef CSS_PROP_TEXT
#undef CSS_PROP_TEXTRESET
#undef CSS_PROP_DISPLAY
#undef CSS_PROP_VISIBILITY
#undef CSS_PROP_CONTENT
#undef CSS_PROP_QUOTES
#undef CSS_PROP_USERINTERFACE
#undef CSS_PROP_UIRESET
#undef CSS_PROP_TABLE
#undef CSS_PROP_TABLEBORDER
#undef CSS_PROP_MARGIN
#undef CSS_PROP_PADDING
#undef CSS_PROP_BORDER
#undef CSS_PROP_OUTLINE
#undef CSS_PROP_XUL
#undef CSS_PROP_COLUMN
#undef CSS_PROP_SVG
#undef CSS_PROP_SVGRESET
#ifdef DEFINED_CSS_PROP_BACKENDONLY
#undef CSS_PROP_BACKENDONLY
#undef DEFINED_CSS_PROP_BACKENDONLY
#endif

#else /* !defined(USED_CSS_PROP) */

#ifdef DEFINED_CSS_PROP_FONT
#undef CSS_PROP_FONT
#undef DEFINED_CSS_PROP_FONT
#endif
#ifdef DEFINED_CSS_PROP_COLOR
#undef CSS_PROP_COLOR
#undef DEFINED_CSS_PROP_COLOR
#endif
#ifdef DEFINED_CSS_PROP_BACKGROUND
#undef CSS_PROP_BACKGROUND
#undef DEFINED_CSS_PROP_BACKGROUND
#endif
#ifdef DEFINED_CSS_PROP_LIST
#undef CSS_PROP_LIST
#undef DEFINED_CSS_PROP_LIST
#endif
#ifdef DEFINED_CSS_PROP_POSITION
#undef CSS_PROP_POSITION
#undef DEFINED_CSS_PROP_POSITION
#endif
#ifdef DEFINED_CSS_PROP_TEXT
#undef CSS_PROP_TEXT
#undef DEFINED_CSS_PROP_TETEXTRESETT
#endif
#ifdef DEFINED_CSS_PROP_TEXTRESET
#undef CSS_PROP_TEXTRESET
#undef DEFINED_CSS_PROP_TEDISPLAYTRESET
#endif
#ifdef DEFINED_CSS_PROP_DISPLAY
#undef CSS_PROP_DISPLAY
#undef DEFINED_CSS_PROP_DISPLAY
#endif
#ifdef DEFINED_CSS_PROP_VISIBILITY
#undef CSS_PROP_VISIBILITY
#undef DEFINED_CSS_PROP_VISIBILITY
#endif
#ifdef DEFINED_CSS_PROP_CONTENT
#undef CSS_PROP_CONTENT
#undef DEFINED_CSS_PROP_CONTENT
#endif
#ifdef DEFINED_CSS_PROP_QUOTES
#undef CSS_PROP_QUOTES
#undef DEFINED_CSS_PROP_QUOTES
#endif
#ifdef DEFINED_CSS_PROP_USERINTERFACE
#undef CSS_PROP_USERINTERFACE
#undef DEFINED_CSS_PROP_USERINTERFACE
#endif
#ifdef DEFINED_CSS_PROP_UIRESET
#undef CSS_PROP_UIRESET
#undef DEFINED_CSS_PROP_UIRESET
#endif
#ifdef DEFINED_CSS_PROP_TABLE
#undef CSS_PROP_TABLE
#undef DEFINED_CSS_PROP_TABLE
#endif
#ifdef DEFINED_CSS_PROP_TABLEBORDER
#undef CSS_PROP_TABLEBORDER
#undef DEFINED_CSS_PROP_TABLEBORDER
#endif
#ifdef DEFINED_CSS_PROP_MARGIN
#undef CSS_PROP_MARGIN
#undef DEFINED_CSS_PROP_MARGIN
#endif
#ifdef DEFINED_CSS_PROP_PADDING
#undef CSS_PROP_PADDING
#undef DEFINED_CSS_PROP_PADDING
#endif
#ifdef DEFINED_CSS_PROP_BORDER
#undef CSS_PROP_BORDER
#undef DEFINED_CSS_PROP_BORDER
#endif
#ifdef DEFINED_CSS_PROP_OUTLINE
#undef CSS_PROP_OUTLINE
#undef DEFINED_CSS_PROP_OUTLINE
#endif
#ifdef DEFINED_CSS_PROP_XUL
#undef CSS_PROP_XUL
#undef DEFINED_CSS_PROP_XUL
#endif
#ifdef DEFINED_CSS_PROP_COLUMN
#undef CSS_PROP_COLUMN
#undef DEFINED_CSS_PROP_COLUMN
#endif
#ifdef DEFINED_CSS_PROP_SVG
#undef CSS_PROP_SVG
#undef DEFINED_CSS_PROP_SVG
#endif
#ifdef DEFINED_CSS_PROP_SVGRESET
#undef CSS_PROP_SVGRESET
#undef DEFINED_CSS_PROP_SVGRESET
#endif
#ifdef DEFINED_CSS_PROP_BACKENDONLY
#undef CSS_PROP_BACKENDONLY
#undef DEFINED_CSS_PROP_BACKENDONLY
#endif

#endif /* !defined(USED_CSS_PROP) */

#ifdef DEFINED_CSS_PROP_NOTIMPLEMENTED
#undef CSS_PROP_NOTIMPLEMENTED
#undef DEFINED_CSS_PROP_NOTIMPLEMENTED
#endif

#ifdef DEFINED_CSS_PROP_SHORTHAND
#undef CSS_PROP_SHORTHAND
#undef DEFINED_CSS_PROP_SHORTHAND
#endif
