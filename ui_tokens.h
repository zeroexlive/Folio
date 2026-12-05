#ifndef FOLIO_UI_TOKENS_H
#define FOLIO_UI_TOKENS_H

/* Reference-shell geometry. Keep these as compile-time constants so the
 * workbench layout has no per-frame allocation or configuration lookup. */
#define FOLIO_UI_TITLE_BAR_PAD 12
#define FOLIO_UI_BRAND_SIZE 34
#define FOLIO_UI_COMMAND_WIDTH 420
#define FOLIO_UI_RAIL_WIDTH 52
#define FOLIO_UI_RAIL_ITEM_HEIGHT 48
#define FOLIO_UI_RAIL_ICON_SIZE 24
#define FOLIO_UI_SIDEBAR_MIN 240
#define FOLIO_UI_SIDEBAR_MAX 420
#define FOLIO_UI_STATUS_PAD 7
#define FOLIO_UI_RADIUS_SMALL 6
#define FOLIO_UI_RADIUS_CONTROL 8
#define FOLIO_UI_RADIUS_PANEL 10
#define FOLIO_UI_RADIUS_SURFACE 0 /* bento flat: sections share one canvas */
#define FOLIO_UI_EXPLORER_ROW_HEIGHT 32
#define FOLIO_UI_EXPLORER_INDENT 18
#define FOLIO_UI_TAB_HEIGHT 42
#define FOLIO_UI_MINIMAP_WIDTH 72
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
