#ifndef FOLIO_UI_TOKENS_H
#define FOLIO_UI_TOKENS_H

/* Reference-workbench targets (FOLIO-UI-IMPLEMENTATION.md §1-2, measured
 * from reference.png at 1330x929 logical). New constants only: existing
 * TAB_HEIGHT / MINIMAP_WIDTH / EXPLORER_ROW_HEIGHT keep their current
 * values until the layout phases switch to the reference targets. Phase 4
 * applied the tab / minimap / explorer-row targets, so their _REF
 * constants were removed. */
#define FOLIO_UI_HEADER_HEIGHT 64
#define FOLIO_UI_STATUS_HEIGHT 41
#define FOLIO_UI_RAIL_WIDTH_EXPANDED 100
#define FOLIO_UI_RAIL_ITEM_EXPANDED 76
#define FOLIO_UI_AI_WIDTH 485
#define FOLIO_UI_AI_HEIGHT 119
#define FOLIO_UI_AI_RIGHT_OFFSET 18
#define FOLIO_UI_AI_ABOVE_STATUS 16
#define FOLIO_UI_RADIUS_FLOATING 16
#define FOLIO_UI_SIDEBAR_DEFAULT 276
#define FOLIO_UI_TITLE_BAR_PAD 12
#define FOLIO_UI_BRAND_SIZE 34
#define FOLIO_UI_COMMAND_WIDTH 300 /* 220px was the merged reference
 * workbench; widened after user feedback that the search pill was
 * still tiny. Funded by removing the header layout-toggle button
 * (~38px) and by the two header spacers, which held ~330px of slack
 * at 1330px; all eight menu labels still fit in full at 1330px. */
#define FOLIO_UI_RAIL_WIDTH 52
#define FOLIO_UI_RAIL_ITEM_HEIGHT 48
#define FOLIO_UI_RAIL_ICON_SIZE 24
#define FOLIO_UI_SIDEBAR_MIN 240
#define FOLIO_UI_SIDEBAR_MAX 420
#define FOLIO_UI_STATUS_PAD 5 /* Phase 4: SM status buttons are ~30px, so pad 5 gives a 40-41px bar. */
#define FOLIO_UI_RADIUS_SMALL 6
#define FOLIO_UI_RADIUS_CONTROL 8
#define FOLIO_UI_RADIUS_PANEL 10
#define FOLIO_UI_RADIUS_SURFACE 0 /* bento flat: sections share one canvas */
#define FOLIO_UI_EXPLORER_ROW_HEIGHT 28 /* Phase 4: reference row height. */
#define FOLIO_UI_EXPLORER_INDENT 18
#define FOLIO_UI_TAB_HEIGHT 52 /* Phase 4: reference tab strip height. */
#define FOLIO_UI_MINIMAP_WIDTH 112 /* Phase 4: reference minimap width. */
#define FOLIO_UI_BREAKPOINT_COMPACT 1180
#define FOLIO_UI_BREAKPOINT_NARROW 920
#define FOLIO_UI_BREAKPOINT_TINY 680
#define FOLIO_UI_BREAKPOINT_SHORT 620

#endif

/* Typography scale (Inter body / Geist display / Geist Mono code).
 * One step per role; do not introduce ad-hoc sizes in surfaces. */
#define FOLIO_TYPE_CAPTION 11
#define FOLIO_TYPE_BODY 13
#define FOLIO_TYPE_TITLE 15
#define FOLIO_TYPE_EDITOR 14
/* Reference density targets (contract §2): UI 14-15, editor 15-16. */
#define FOLIO_TYPE_BODY_REF 14
#define FOLIO_TYPE_EDITOR_REF 15
