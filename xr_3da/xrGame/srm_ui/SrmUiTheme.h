#pragma once

// The look of the demo editor's interface (spec 11.2): every colour, metric and duration the
// front end uses is a named constant of this header and of no other file.
// Colours are 0xAARRGGBB with straight (not premultiplied) alpha. Lengths are pixels at the
// reference height of 1080; the caller multiplies them by the interface scale and rounds.
// The three functions are defined in SrmUiDraw.inl.
// The sections for panels, timeline, inspector, palette, world layer, shell and statistics came with
// the copy from the TAS editor; the TasEd files that their comments name exist only there.

namespace srmui { namespace ui {

typedef unsigned Color;

const Color kPanelFill = 0xE00E1116, kPanelLine = 0x0FFFFFFF, kText = 0xFFE8EDF2, kTextDim = 0xFF8B96A3, kTextOff = 0xFF4A535E;
// Placeholder text of an empty editable field: the dim text colour at 0.75 alpha (kTextOff is for
// disabled fields only).
const Color kTextPlaceholder = 0xBF8B96A3;
const Color kAccent = 0xFF35D6FF, kAccentHot = 0xFF7BE6FF, kAccentText = 0xFF9BE9FF, kOnAccent = 0xFF0E1116;
const Color kCatTrigger = 0xFF35D6FF, kCatKeys = 0xFFFFB020, kCatLook = 0xFFB28DFF, kCatPulse = 0xFF5CE08A, kCatMacro = 0xFFFF6FB5, kCatConsole = 0xFF9AA4AF;
const Color kVerified = 0xFF39FF14, kWarning = 0xFFFFC53D, kError = 0xFFFF4D5E, kStart = 0xFFFFC53D;
const Color kWidget = 0x14FFFFFF, kWidgetHot = 0x24FFFFFF, kFieldFill = 0x0DFFFFFF, kFieldLine = 0x1AFFFFFF;
const float kRadiusPanel = 8, kRadiusWidget = 8, kRadiusField = 6, kTopBarH = 44, kOutlineW = 260, kInspectorW = 340, kPaletteH = 108, kTimelineH = 126, kGap = 12;
const float kHoverSeconds = 0.14f, kSlideSeconds = 0.18f, kPlacePulseSeconds = 0.40f;
enum EFont { eFontSmall = 0, eFontBody, eFontTitle, eFontBig, eFontCount };     // 13, 15, 18, 24 px, Segoe UI Semibold

const Color kWhite = 0xFFFFFFFF;

// The shadow under a panel: 12 px at 40 % (CDrawList::Shadow). It reaches further down than up,
// by kShadowDrop of its size.
const Color kShadow = 0x66000000;
const float kShadowSize = 12, kShadowDrop = 0.25f;

// What the atlas is built from. Fonts: the sizes in the order of EFont; glyph coverage becomes
// alpha as coverage ^ (1 / kTextGamma), which keeps light text on dark panels as heavy as the
// face is. Icons: a cell of kIconPx, drawn on a grid of as many units with lines kIconLine units
// wide; kIconGlass is the opacity of a see-through face (the gate).
const float kFontPx[eFontCount] = { 13, 15, 18, 24 };
const float kMinFontPx = 11;                                                    // no font is rasterised smaller: small windows keep readable text
const float kMinFontPxBy[eFontCount] = { 11, 12, 14, 17 };                      // each size's own floor (each at least kMinFontPx): at 720 the ladder keeps its steps
const float kTextGamma = 1.8f;
const float kIconPx = 24, kIconLine = 2.2f, kIconGlass = 0.25f;

// Widgets (SrmUiWidgets.h), sizes as the mockup draws them. kHitMinH: no row or button is harder
// to hit than this; kTransportH: the buttons of the transport.
const float kHitMinH = 28, kTransportH = 44, kButtonH = 32, kFieldH = 30, kChipH = 28, kTabH = 24, kRowH = 44, kMenuRowH = 30, kToastH = 32;
const float kPadX = 12, kChipPadX = 12, kTabPadX = 14, kFieldPadX = 8, kIconSmallPx = 16, kIconButtonPx = 20;
const float kCaretW = 2, kFocusLineW = 1.5f, kScrollBarW = 6, kScrollBarMinH = 24, kScrollStepPx = 48, kTooltipGap = 16, kLetterSpacing = 1;
// A scroll view fades out over kScrollFadePx at an edge where more content waits, in kScrollFadeSteps bands.
const float kScrollFadePx = 16;
const int kScrollFadeSteps = 4;
const float kDialRing = 10, kDialNeedle = 3, kDialKnob = 9, kDialKnobLine = 2;
const float kChipFill = 0.20f, kChipFillHot = 0.30f, kChipFillSelected = 0.36f, kChipLineSelected = 0.70f;      // tint opacities
const float kHotLift = 0.16f;                // an opaque fill under the pointer is mixed this far towards white
const float kDisabledFade = 0.45f;           // a disabled widget's fill keeps this much of its opacity
const float kDragFine = 0.1f;                // Left Ctrl: drags are ten times finer
const float kFieldDragStart = 4;             // pixels the pointer moves sideways before a press on a number field becomes a drag
const float kTooltipSeconds = 0.5f, kCaretBlinkSeconds = 0.53f, kToastSeconds = 4;          // a toast slides in over kSlideSeconds and stays kToastSeconds
// Widget metrics by widget (reference pixels, or ratios).
const float kIconLargeFromH = 36;                                                 // IconButton: boxes this high get kIconButtonPx icons, smaller ones kIconSmallPx
const float kChipIconGap = 6, kChipCloseW = 26, kChipCloseDisc = 9, kChipCloseShift = 3, kChipCloseGap = 2;
const float kChipInkMix = 0.5f;                                                   // text of a tinted chip or tab: the tint mixed this far towards white
const float kChipCloseHotAlpha = 1.6f;                                            // the disc under a hot close cross: kWidgetHot times this
const float kTabGap = 4, kSegmentDividerInset = 7, kSegmentTextInset = 4, kFieldCaptionGap = 8;
const float kFieldDragLine = 0.6f;                                                // opacity of the accent line of a number field being dragged
const float kMenuPad = 4, kMenuMinW = 160;
const float kSettingsChipGap = 6, kSettingsLabelGap = 16, kSettingsChipH = 24;     // the settings page of the menu: between choices, after a row's label; a choice's height
const float kReferenceHeight = 1080, kMinDrawScale = 0.5f, kMaxDrawScale = 3;   // DrawScale: height / kReferenceHeight times the interface scale, held to this range (below 0.5 grown widgets meet their neighbours)
const float kTextPadY = 4, kTextPadMinPx = 2;                                    // a widget that holds text has at least its line plus kTextPadY (scaled, never under kTextPadMinPx device pixels) above and below
const float kToastPadX = 16, kToastDot = 4, kToastDotGap = 10, kToastSpacing = 8;
const float kTooltipPadX = 10, kTooltipH = 28, kTooltipDrop = 6;
const float kScrollTrackInset = 2, kScrollTrackRight = 3, kScrollHitExtra = 4;
const float kDialRadiusRatio = 56.f / 132.f, kDialNeedleRatio = 0.87f, kDialKnobGrow = 1, kDialAltDegPerPx = 0.1f;   // the mockup: radius 56 in a box of 132
const Color kFieldLineHot = 0x33FFFFFF, kFieldFillHot = 0x14FFFFFF, kFieldFillFocus = 0x1FFFFFFF, kPressShade = 0x26000000;
// The multi-line text area (TextArea) and the script text window that uses it.
const EFont kTextAreaFont = eFontSmall;
const float kTextAreaPadX = 6, kTextAreaPadY = 4, kTextAreaGutterPad = 8;       // inside the box: beside the text, above the first line; either side of the line numbers
const int kTextAreaTabSpaces = 4, kTextAreaUndoMax = 200;                       // a Tab advances to the next multiple of this many space widths; undo steps kept
const float kTextAreaWheelLines = 3;                                            // lines one wheel notch scrolls
const Color kTextAreaGutterFill = 0x26000000, kTextAreaGutterText = 0xFF5F6A77, kTextAreaCurrentLine = 0x0AFFFFFF;
const float kScriptTextPanelW = 0.62f, kScriptTextPanelH = 0.80f;               // the script text window: its share of the screen
const float kScriptTextPanelMinW = 640, kScriptTextPanelMinH = 360, kScriptTextPad = 16, kScriptTextBarH = 40, kScriptTextButtonW = 96;
const Color kTextSelection = 0x5535D6FF, kRowHot = 0x0FFFFFFF, kRowSelected = 0x2935D6FF, kMenuFill = 0xF5161A21, kScrollThumb = 0x33FFFFFF, kScrollThumbHot = 0x66FFFFFF;

// Panels (TasEdPanels.h, TasEdLayout.inl, TasEdTopBar.inl, TasEdOutline.inl, TasEdMenu.inl), reference pixels.
// Top bar: the gaps between its groups and neighbours, the name block, the transport, the least a
// chip or the name may shrink to at small sizes, and the buttons' side padding.
const float kTopBarGap = 16, kTopBarGapNear = 8, kTopBarGapTight = 2, kTopBarNameW = 300, kTopBarNameMinW = 96, kTopBarChipMinW = 96;
const float kTopBarMenuDrop = 6;                                         // the main menu's top below the bar
const float kTopBarMinH = 24;                                            // device pixels: the bar is never lower than its tallest widget at the minimum font size
const float kTopBarTextPadY = 2;                                         // a chip of the bar has at least this above and below its text's line
const float kTopBarWarningW = 180;                                 // the warning chip gives up width down to this before the read-out's small text goes
const float kToastMinW = 280;                                            // the toast band is never narrower than this
const float kTransportW = 44, kTransportSmallW = 28, kTopBarButtonPadX = 14, kTopBarLiveW = 36, kTopBarTextGap = 10, kTopBarDot = 8, kPaletteTimelineGap = 8;      // the mockup leaves 8 between the palette and the timeline, 12 elsewhere
const float kStopGlyph = 10, kStopGlyphRadius = 2, kLoopGlyphRadius = 6, kLoopGlyphLine = 2, kLoopHead = 4, kLoopHeadHalf = 3.5f;
const float kLoopArcFrom = 0.7f, kLoopArcTo = 5.6f;                       // radians, clockwise from up: the gap is at the top
const float kAscentRatio = 0.8f;                                         // ascent of a font over its line height, to put text of two sizes on one base line
// Outline: padding of the panel, the caption's height, the columns of a row.
const float kOutlinePadX = 8, kOutlinePadY = 12, kOutlineCaptionH = 24, kOutlineCaptionPadX = 8, kOutlineRowGap = 2, kOutlineRowPadY = 2;
const float kOutlineDotX = 13, kOutlineDotR = 5, kOutlineIndexX = 28, kOutlineTextX = 56, kOutlineTickW = 52, kOutlineTickPad = 8, kOutlineTextGap = 8;
const float kOutlineDragStart = 4, kDropLine = 2;                        // pixels the pointer moves before a press becomes a drag; the insertion line
const float kOutlineThumbGap = 4;                                        // between the rows and the scroll thumb while the list scrolls
const int kToastMax = 5;                                                 // toasts that are shown at once
const float kToastInfoSeconds = 3, kToastErrorSeconds = 6;               // how long a toast stays (after it has slid in)

// Timeline (TasEdTimeline.inl), reference pixels measured from the panel's top as the mockup draws it:
// the ruler's row, where the shaded air spans and the speed graph begin, the row of the pips, the
// lanes at the bottom (keys and strafebot kTimelineLaneTallH high with their letters inside, jump
// kTimelineLaneH between them, the thrown projectiles kTimelineLaneH high under the strafebot,
// kTimelineLaneGap between and kTimelineLaneBottom below).
const float kTimelinePadX = 12, kTimelineRulerH = 22, kTimelineBodyTop = 26, kTimelinePipY = 34, kTimelineGraphTop = 42, kTimelineGraphGap = 3;
const float kTimelineLabelDx = 3, kTimelineGraphLine = 2, kTimelineLiveLine = 1.5f, kTimelineGridLine = 1, kTimelinePlayheadW = 2;
const float kTimelinePipR = 6, kTimelinePipRSelected = 8, kTimelinePipRing = 2, kTimelinePipHitPad = 4, kTimelinePipHotRing = 1.5f, kTimelinePipStack = 9;
const float kTimelineLaneH = 5, kTimelineLaneGap = 1, kTimelineLaneBottom = 8, kTimelineLetterPad = 4;
const float kTimelineLaneTallH = 14, kTimelineLaneAlpha = 0.75f;                 // the keys and strafebot lanes; the jump lane's fill opacity
const float kTimelineLaneTallAlpha = 0.30f;                                      // the keys and strafebot lanes' fill opacity: tinted bands behind playhead and pips
const float kTimelineLaneMinMarkW = 6;                                           // the least width of a jump-lane run, centred on the run
const float kTimelineClusterPx = 6, kTimelineClusterPadX = 6, kTimelineClusterZoomNotches = 4;   // pips closer than this become one mark with a count; a click on it zooms in by as many wheel notches
const float kTimelineClusterMaxPx = 48;                                          // a mark this wide takes no more rows: the next close row starts a new mark
const float kTimelineFallbackTickSeconds = 0.01f;                               // when the model gives no tick length
const int kTimelineBubbleDecimals = 3, kTimelinePointsPerBucket = 2;             // the playhead's seconds; the speed line's points per bucket of columns (lowest and highest)
const float kTimelineBubbleH = 20, kTimelineBubbleY = 2, kTimelineBubblePadX = 10;
const float kTimelineFlagW = 10, kTimelineFlagH = 12, kTimelineFlagLine = 1.5f, kTimelineMarkerW = 2, kTimelineMarkerHit = 5, kTimelineMarkerFlag = 8;
const float kTimelineFlagRadius = 2, kTimelinePipHotGap = 3, kTimelinePoleAlpha = 0.5f, kTimelineMarkerAlpha = 0.8f, kTimelineFrontLineAlpha = 0.7f, kTimelineNoticeW = 2, kTimelineNoticeH = 5, kTimelineNoticeGap = 4;
const float kTimelineAdvanceY = 48, kTimelineAdvanceH = 22, kTimelineAdvancePadX = 10, kTimelineAdvanceGap = 6;
const float kTimelineDragStart = 4, kTimelineZoomStep = 1.25f, kTimelineDefaultTicks = 800, kTimelineMinTopSpeed = 1;
const float kTimelineGraphFill = 0.18f, kTimelineDimAlpha = 0.4f, kTimelineHoverAlpha = 0.25f, kTimelineFrontW = 72, kTimelineFrontAlpha = 0.35f;
const int kTimelineMaxLinePoints = 800, kTimelineMaxFillStrips = 600, kTimelineMaxLabels = 200;
const float kTimelineRampPx = 16;                                                // the predicted speed line changes its trail colour (SpeedColor) at most this often
const Color kTimelineGrid = 0x1AFFFFFF, kTimelineAir = 0x0FFFFFFF;

// Inspector (TasEdInspector.inl), reference pixels as the mockup draws it: padding and the gap
// between sections, the heading (dot, title, tick), the gate's grid of fields with their captions
// above, the key pad (keys of kKeyPadKey in a cross, the other keys kKeyPadSmallH high in a
// column at its right and a row under it), the yaw dial's box and its step buttons, chips, the 2 by 2 numbers.
// Buttons that repeat while held fire after kRepeatDelaySeconds, then every kRepeatSeconds.
const float kInspectorPad = 16, kInspectorGap = 10, kInspectorHeaderH = 24, kInspectorDotR = 6, kInspectorDotGap = 10, kInspectorGridGap = 8, kInspectorCaptionGap = 4;
const float kKeyPadKey = 44, kKeyPadGap = 6, kKeyPadSideGap = 16, kKeyPadSmallH = 30;
const float kInspectorDialBox = 132, kInspectorDialGap = 16, kInspectorStepH = 32, kInspectorStepGap = 6;
const float kInspectorStepTextInset = 3;     // the yaw steps' text inset: "+0.1" in figures of one width fits a quarter of the column at 1080
const float kInspectorChipGap = 8, kInspectorChipDragStart = 4, kInspectorStatGap = 10, kInspectorCountFieldW = 64, kInspectorAddWaitW = 92, kInspectorSegmentPadX = 12;
const float kInspectorDropLine = 2, kInspectorBannerH = 28, kInspectorReadOnlyFade = 0.55f;
// The inspector's number fields: value per pixel dragged, and the ranges (metres, degrees, steps, degrees per second).
const float kInspectorMetresPerPx = 0.01f, kInspectorDegreesPerPx = 0.5f, kInspectorCountPerPx = 0.2f, kInspectorPitchPerPx = 0.2f, kInspectorSpeedPerPx = 0.1f;
const float kInspectorPositionMax = 100000, kInspectorExtentMin = 0.01f, kInspectorExtentMax = 1000, kInspectorCountMax = 1000000, kInspectorPitchMax = 90, kInspectorSpeedMax = 100000;
const float kRepeatDelaySeconds = 0.40f, kRepeatSeconds = 0.06f;
// The dial's box takes at most kInspectorDialShare of the content's width; the read-only banner holds
// up to two lines of its reason, each kInspectorBannerLineH high.
const float kInspectorDialShare = 0.45f, kInspectorBannerLineH = 16;

// Palette (TasEdPalette.inl): padding, the gap under the tabs, tiles (kTileW by kTileH, wider when
// a label needs it), their tint opacities, the mark of an element that ends prediction, the option
// strip of the Macros tab (captions above segmented controls), the scroll arrows of a row of tiles
// that does not fit, and the pointer's travel before a press on a tile becomes a drag.
const float kPalettePadX = 12, kPalettePadY = 8, kPaletteRowGap = 8, kPaletteHintGap = 16;
const float kTileW = 104, kTileH = 60, kTileGap = 8, kTileIconGap = 4, kTileLabelPadX = 8, kTileMarkR = 3, kTileMarkInset = 8, kTileLineArmed = 2;
const float kTileMarkRim = 1.5f;                                                 // the dark rim (kOnAccent) under the mark, so that it reads on every tint
const float kTileFill = 0.08f, kTileFillHot = 0.20f, kTileFillArmed = 0.34f, kTileLine = 0.22f, kTileLineHot = 0.45f, kTileGhostAlpha = 0.85f;   // fill and line at rest, hovered, armed
const float kStripGap = 16, kStripSegmentPadX = 10, kStripCaptionGap = 4, kPaletteArrowW = 28, kPaletteDragStart = 6;
// The option strip is shown while it takes at most kPaletteStripShare of the row; a right click that
// moves less than kPaletteDragStart disarms (a longer right drag looks around and keeps the tile armed).
const float kPaletteStripShare = 0.6f;
// The dragged tile hangs kTileGhostOffset below and right of the pointer; outside the palette it is
// drawn at kTileGhostWorldAlpha.
const float kTileGhostOffset = 14, kTileGhostWorldAlpha = 0.6f;
const Color kCatMeasure = 0xFF5FD4C4;

// World layer (TasEdWorldLayer.inl, TasEdGizmo.inl; spec 12, X7, X8, X13). Pixels are reference
// pixels on the screen, metres are world lengths, alphas are opacities 0 to 1.
// Trail: the bright core and its soft halo, the see-through pass, the part beyond SimulatedTo,
// the paler part outside the selected row, the thin edges (unvouched, verified, the bot's ticks),
// the least spacing of ribbon points, the flowing dashes of play and the dashes of a predicted part
// that differs from the live run. kWorldTrailBudget: vertices of every trail ribbon and edge of a
// frame, both passes together.
// The trail's dark rim (kWorldTrailRimPx each side of the core) and the curtain under a jump's arc
// (alpha at the arc and at the ground).
const Color kWorldTrailRim = 0x990A0D11;
const float kWorldTrailRimPx = 1.5f, kWorldCurtainTop = 0.34f, kWorldCurtainBottom = 0.04f;
const float kWorldTrailPx = 3, kWorldHaloPx = 14, kWorldHaloAlpha = 0.30f, kWorldSeeThrough = 0.25f, kWorldOldAlpha = 0.35f, kWorldPaleAlpha = 0.72f;
const float kWorldPaleHaloAlpha = 0.2f;                                          // outside the selected row's stretch the halo has this part of its alpha: the stretch glows, the rest is a clean line
const float kWorldEdgePx = 1.5f, kWorldEdgeOffsetPx = 3, kWorldBotPx = 1, kWorldMinStepPx = 1.5f, kWorldCullMarginPx = 64;
const float kWorldFlowDashWidth = 1.6f, kWorldFlowMaxStepSeconds = 0.25f;   // a flowing dash's core is this many times as wide; a frame's time counts up to this much
const float kWorldFlowDashM = 1.2f, kWorldFlowLift = 0.55f, kWorldFlowGlow = 3, kWorldDiffDashM = 0.6f;   // a flowing dash: colour moved away from the trail's (kWorldFlowLift of the way), halo kWorldFlowGlow times as strong
const float kWorldFlowLightLuma = 0.75f;   // above this luma (0.2126 R + 0.7152 G + 0.0722 B) a dash's core darkens towards kOnAccent by kWorldFlowLift instead
const int kWorldTrailBudget = 40000;
// The cost of a frame (spec U3): the path is indexed in chunks of kWorldChunkSamples samples; a frame
// reads and projects at most kWorldTrailReadBudget samples of the trail (strides grow until they
// fit), and a pick looks at up to kWorldPickRefineSamples samples between two projected ones.
const int kWorldChunkSamples = 256, kWorldTrailReadBudget = 24000, kWorldPickRefineSamples = 256;
// Thinning to the vertex budget: up to kWorldThinAttempts tries, the spacing grown each time by the
// overshoot times kWorldThinGrow.
// One dot per tick where consecutive samples are more than kWorldTickDotPx apart on the screen (the
// camera is close): radius, its dark rim, at most kWorldTickDotMax dots a frame.
const float kWorldTickDotPx = 12, kWorldTickDotR = 2.5f, kWorldTickDotRimPx = 1.5f;
const int kWorldTickDotMax = 600;
const Color kWorldTickDotRim = 0xE60E1116;
const int kWorldThinAttempts = 40;
const float kWorldThinGrow = 1.02f;
const Color kWorldBot = 0xFFD94BFF, kWorldLive = 0xFF39FF14;
// Thrown projectiles (design 2026-11-27-tas-fire-zoom-prediction, 5.4), in the world and in the timeline's
// throws lane: a grenade amber-red (redder than the ramp's orange, yellower than kError's wall red), a bolt
// a pale sand (warmer than the ramp's near white). The arc's width, the ring at its first impact (radius
// and line), the marker of the flying projectile at the playhead (radius, dark rim) and the lift of a
// throw's pill above its point.
const Color kWorldGrenade = 0xFFFF5A1F, kWorldBolt = 0xFFD8CDB0;
const float kWorldThrowPx = 2, kWorldThrowImpactM = 0.25f, kWorldThrowRingPx = 2, kWorldThrowMarkR = 4, kWorldThrowMarkRimPx = 1.5f, kWorldThrowPillLift = 18;
// Node discs: radius, ring, the selected ring and its pulse, the gap between two discs of one
// tick, the pop of a newly placed node (from kWorldPopFrom up to kWorldPopScale and back to 1 over
// kPlacePulseSeconds), the highlight of a drop target, the badges at the right of a disc.
const float kWorldDiscEdgeShade = 0.35f;                                         // a disc's edge: its colour this far towards kOnAccent
const float kWorldDiscR = 13, kWorldDiscRing = 3, kWorldDiscSelR = 20, kWorldDiscSelRing = 3, kWorldDiscSelAlpha = 0.9f, kWorldPulseHz = 1.1f, kWorldPulseDepth = 0.2f;
const float kWorldDiscHotAlpha = 0.5f;                                           // a hovered disc's thin ring: weaker than the selection's
const float kWorldDiscGap = 6, kWorldPopFrom = 0.6f, kWorldPopScale = 1.15f, kWorldHitPadPx = 3;
const float kWorldBadgeH = 16, kWorldBadgePadX = 5, kWorldBadgeGap = 3, kWorldBadgeDx = 6, kWorldBadgeFill = 0.88f, kWorldBadgeTint = 0.30f;
const int kWorldBadgeMax = 5;
// Discs that would cover each other: the leader from a displaced disc to its sample, the dot on the
// sample, the stacked discs behind a disc that stands for several rows (offset up and right).
const float kWorldDiscLeaderPx = 1.5f, kWorldDiscAnchorR = 2.5f, kWorldDiscStackPx = 4, kWorldFocusMinM = 1, kWorldDiscReachDiameters = 3;
const int kWorldDiscMaxGroup = 3;
const float kWorldDiscStackAlpha = 0.6f;
const Color kWorldDiscLeader = 0xB4C8D2E0;
// A released key's badge is hollow: its outline at this opacity of the key's colour.
const float kWorldBadgeReleasedLine = 0.7f;
// Gates: faces, edges, the state of a gate that the playhead has not reached yet, the crossing
// arrow, the see-through pass of the edges; level changers; splits and reference points.
const float kWorldGateFace = 0.14f, kWorldGateFaceSel = 0.26f, kWorldGateEdgePx = 2, kWorldGateEdgeSelPx = 3, kWorldGateWaitAlpha = 0.5f, kWorldGateSeeThrough = 0.35f;
const float kWorldArrowM = 1.2f, kWorldArrowHeadM = 0.3f, kWorldArrowPx = 2, kWorldArrowHeadSpread = 0.6f;   // a head's half width is its length times the spread
const float kWorldChangerFace = 0.22f, kWorldLabelGap = 6, kWorldSplitFace = 0.10f, kWorldRefDotR = 4, kWorldRefLinePx = 1.5f;
const Color kWorldChanger = 0xFFB28DFF, kWorldChangerText = 0xFFC9B4FF;
// A level changer's sphere: the rings of latitude and the segments around of its filled surface (the
// three great circles of its outline have as many segments).
const int kWorldSphereRings = 8, kWorldSphereSegments = 16;
// The elevator zone (spec 12): turquoise, away from every stop of the trail's speed ramp below (the
// nearest, pale blue 0xFF86B2FF, is 109 off in red); the opacity of its fill, of its outline, and of
// the outline's see-through pass in the editor.
const Color kWorldLiftZone = 0xFF19E0D0;
const float kWorldLiftZoneFill = 0.28f, kWorldLiftZoneEdge = 0.9f, kWorldLiftZoneSeeThrough = 0.18f;
// A volume (gate, level changer, split zone) whose box, grown by this margin in metres, holds the
// camera is drawn without its faces: from inside, a face would cover the whole view.
const float kWorldVolumeInsideM = 0.3f;
// ... and a face of a volume is filled only while it takes at most this part of the world view's area
// (a camera beside a large volume would see one plane over the lower half of the view), else only its outline is drawn.
const float kWorldVolumeFillMaxScreen = 0.15f;
// Jumps: the marks on the ground at take-off and landing, the pill at the apex with its dashed
// leader, the ring that spreads from a landing mark when the playhead passes it.
const float kWorldMarkM = 0.35f, kWorldMarkPx = 2, kWorldPillH = 26, kWorldPillPadX = 13, kWorldPillLift = 40, kWorldPillAlpha = 0.88f, kWorldLeaderDash = 3, kWorldLeaderGap = 5;
// Notices on the trail (plan 3 Task 24): the dot of a notice and of a point notice, the alpha of a
// point notice's dot, the lift of a notice's pill above its dot and its leader line; the horizon's
// marker uses the same sizes. The light rim around a notice's dot (and the finish's dot of a tail not
// covered), and the horizon's ring: its gap outside the dot's radius and its line width.
const float kWorldNoticeDotR = 5, kWorldNoticePointDotR = 3, kWorldNoticePointAlpha = 0.7f, kWorldNoticeLift = 22, kWorldNoticeLeaderPx = 1.5f, kWorldNoticeLeaderAlpha = 0.7f;
const float kWorldNoticeRimPx = 1, kWorldHorizonRingGapPx = 3, kWorldHorizonRingPx = 3;
const float kWorldPillOtherAlpha = 0.55f;                                        // a jump pill other than the next one (or the selected row's): this part of its opacity
const float kWorldLandRingSeconds = 0.5f, kWorldLandRingPx = 44, kWorldLandRingLine = 2;
const int kWorldCircleSegments = 24;
// The intent ray of a node that sets the yaw, the ghost (capsule, view arrow, tooltip), the bubble of a yaw drag.
const float kWorldIntentM = 1.6f, kWorldIntentPx = 2.5f;
const float kWorldGhostR = 0.3f, kWorldGhostH = 1.8f, kWorldGhostEye = 1.6f, kWorldGhostArrowM = 0.8f, kWorldGhostPx = 1.5f, kWorldGhostDash = 4, kWorldGhostDashGap = 3;
const float kWorldTipPadX = 12, kWorldTipPadY = 8, kWorldTipGap = 16, kWorldTipAlpha = 0.92f, kWorldGroundProbeM = 100;
// The ghost's view arrow is kWorldGhostArrowWidth times its lines; a ray into the level looks kWorldRayProbeM far;
// the mark of a drop on the trail: ring radius and line.
const float kWorldGhostArrowWidth = 1.5f, kWorldRayProbeM = 1000, kWorldDropMarkR = 8, kWorldDropMarkRing = 2;
// Gizmos: square handles, how near the pointer must be, the yaw ring around a gate, the vertical
// handle above it, the least half size of a gate, the world dial (an arc on the ground around the
// node with a knob on the look direction).
const float kWorldHandlePx = 10, kWorldHandleLine = 1.5f, kWorldHandleHitPx = 12, kWorldRingMarginM = 0.6f, kWorldRingPx = 2, kWorldVerticalM = 0.6f, kWorldGateMinHalf = 0.05f, kWorldGateRingAlpha = 0.7f;
// A move handle that a disc would cover stands kWorldHandleClearPx outside it.
const float kWorldHandleClearPx = 4;
const float kWorldDialRingGapM = 0.5f;      // the world dial's radius differs from the gate's yaw ring by at least this (it grows past the ring)
const float kWorldGizmoClearPx = 6;         // the discs of other rows stand this far outside the selected gate's gizmo and dial
const float kWorldDialM = 1.6f, kWorldDialArcDeg = 40, kWorldDialPx = 4, kWorldDialRingPx = 2, kWorldDialRingAlpha = 0.35f, kWorldDialKnobR = 9, kWorldDialKnobLine = 2;
// Picking and placing: a click moves less than kWorldClickSlop; the trail is hit within
// kWorldTrailPickPx; with snap path on, a drop (and a dragged gate) within kWorldSnapPathPx of the trail lands on it;
// with snapping off, ground or grid, a gate placed away from the trail stands across a path within
// kWorldPathNearPx, else facing the actor.
const float kWorldClickSlop = 4, kWorldTrailPickPx = 12, kWorldPathNearPx = 40, kWorldSnapPathPx = 120, kWorldDropDistanceM = 10;
// A sample of the trail takes a snapping drop only where the actor moves: its place differs from the place
// one tick before or after by at least kWorldSnapMoveM (half a metre per second at the 10 ms tick).
const float kWorldSnapMoveM = 0.005f;

// The trail's speed ramp (spec 12, spread by Task 9 over the speeds a run has): horizontal speed in
// m/s to colour, linear between the stops: blue at rest and walking, pale blue, near white at a run
// (6.5 m/s), peach, orange from a fast strafe chain (13 m/s) up. Red (kError) stays for wall contact
// and violet (kWorldBot) for the bot, so the ramp holds neither.
const int kSpeedStops = 5;
const float kSpeedStopAt[kSpeedStops] = { 0, 3.5f, 7, 10, 13 };
const Color kSpeedStopColor[kSpeedStops] = { 0xFF4D8DFF, 0xFF86B2FF, 0xFFEEF3F8, 0xFFFFC08A, 0xFFFF8A3D };
const Color kSpeedSlow = 0xFF4D8DFF, kSpeedFast = 0xFFFF8A3D;

// The shell (TasEdShell.h): the opening glide of spec X1, the longest frame the camera moves by, the
// hint of an empty script (a pill kShellHintGap above the palette, or the timeline when it is hidden).
const float kShellIntroSeconds = 1.2f, kShellMaxFrameSeconds = 0.25f;
// The follow camera (X1): it aims at the trail kShellFollowAheadSeconds ahead of the playhead and
// opens kShellFollowDistanceM from there, kShellFollowPitchDeg down and kShellFollowSideDeg to the side
// of the direction of travel, so that a straight route lies across the picture, not up it.
const float kShellFollowAheadSeconds = 0.7f, kShellFollowDistanceM = 20, kShellFollowPitchDeg = 40, kShellFollowSideDeg = 55;
const float kShellFollowMinTravelM = 0.5f;          // less travel than this ahead: the direction of travel is the actor's yaw
const int kShellSelectionHistory = 4096;             // steps of the undo history whose selection the shell remembers (undo and redo restore it)
const float kShellHintEdgePx = 1, kShellHintEdgeAlpha = 0.35f;     // the hint's edge in the start's colour
const float kShellFocusPadM = 1.5f;                                 // Focus frames the selected rows' samples with this much room (and at least this radius)
const float kShellNearM = 0.1f, kShellFarM = 2000;                  // the editor's projection planes (the world layer's matrices)
const float kShellHintH = 34, kShellHintPadX = 18, kShellHintGap = 12, kShellHintDotR = 4, kShellHintDotGap = 10;
// The question before leaving with unsaved edits (Task 18 of plan 2, play test P19): a panel in the middle
// of the screen over a shade of the whole screen, at least kLeavePanelMinW wide (as wide as its texts
// need, at most the screen less kGap on each side): the question in the title font, the line under it in
// the body font, then the buttons in a row at its right, kLeaveButtonGap apart, kLeavePanelPad inside.
const float kLeavePanelMinW = 440, kLeavePanelPad = 20, kLeaveLineGap = 8, kLeaveButtonGap = 8, kLeaveButtonsTop = 20;
const Color kLeaveShade = 0x8C000000;
// The export dialog's name step ("Export script"): the leave question's panel with a text field in it,
// at least kExportPanelMinW wide, the field kExportFieldGap under the folder line and above the status line.
const float kExportPanelMinW = 560, kExportFieldGap = 12;

// The statistics drawer (TasEdStatsPanel.inl; spec 13, X14, X15): kStatsW wide at the left, directly
// above the palette, at most kStatsH high; the outline above it keeps at least kStatsOutlineMinH or
// gives way, the world keeps kStatsWorldMinW, and a drawer narrower than kStatsMinW is not shown.
// Inside: padding, the tab strip, the summary's tiles (two columns, a caption over a big number),
// tables (a header and rows, columns kStatsColGap apart, every other row faintly lit), the compare
// picker's buttons. kStatsW is 470 wide so the Nodes table's Position column fits three-decimal
// coordinates at 1920 by 1080.
const float kStatsW = 470, kStatsH = 400, kStatsMinW = 220, kStatsOutlineMinH = 150, kStatsWorldMinW = 160;
const float kStatsPad = 14, kStatsTabsH = 28, kStatsGap = 12, kStatsTileH = 66, kStatsTileGap = 8, kStatsTilePadX = 12, kStatsTilePadY = 9;
const float kStatsRowH = 28, kStatsHeaderH = 22, kStatsColGap = 10, kStatsCellPadX = 8, kStatsButtonGap = 6, kStatsDeltaPadX = 8;
const float kStatsFirstColShare = 0.45f;                                         // a table's first column keeps its widest cell up to this part of the table's width
// Room above and below a text that sets a row's, tile's or pill's height (kStatsTextPadY) and the tab
// strip's (kStatsTabsTextPadY). While the path changes, the drawer's numbers and the lead are
// refreshed at most every kStatsRefreshSeconds.
const float kStatsTextPadY = 2, kStatsTabsTextPadY = 4, kStatsRefreshSeconds = 0.25f;
const Color kStatsTile = 0x0AFFFFFF, kStatsRowAlt = 0x07FFFFFF;
// The comparison (spec 13 Compare): green while this path is ahead, red while behind, as the mod's
// timer colours its splits (the difference sits on a tint of its colour); the other path's trail
// and ghost in kStatsCompare. The lead lane in the timeline (kStatsLeadH high, between the speed
// graph and the keys lane, which the graph gives its lower part for): a zero line, columns up
// (ahead) or down (behind), scaled to the largest lead in view and at least kStatsLeadMinSeconds.
const Color kStatsAhead = 0xFF3DDC84, kStatsBehind = 0xFFFF5A5F, kStatsCompare = 0xFFB0B8C0;
const float kStatsDeltaTint = 0.16f, kStatsLeadH = 20, kStatsLeadGap = 3, kStatsLeadMinSeconds = 0.05f, kStatsLeadZeroAlpha = 0.35f, kStatsLeadAlpha = 0.85f;
const float kStatsTrailPx = 2, kStatsTrailSeeThrough = 0.3f;
const int kStatsTrailMaxPoints = 2000;                                  // the other path's trail: at most this many points a frame
const int kStatsLeadColumns = 32;                                       // the lead lane: a column's leads are sampled at most this many times

Color WithAlpha(Color c, float alpha01);                                         // multiplies the alpha
Color Mix(Color a, Color b, float t);
Color SpeedColor(float horizontal_speed);                                        // trail ramp: kSpeedStopColor at kSpeedStopAt, linear between, the last colour above

}}
