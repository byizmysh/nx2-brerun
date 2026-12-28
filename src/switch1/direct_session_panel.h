// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "direct_session.h"

// Draw with the same atlas and preallocated surface as the regular HUD.
enum { BR_NOTICE_W=408, BR_NOTICE_H=154 };
static inline void br_session_panel(BrPaint *p,const BrStats *s,unsigned issue,int rows,int side) {
    if (!issue) return;
    const int x=rows?bv_left(side):0, y=rows?BR_MENU_TOP+rows*BR_MENU_STEP:0;
    const int width=rows?bv_span(side):BR_NOTICE_W;
    const int pool=issue==BR_POOL_REFUSED;
    const int tight=pool || (s->limit && s->used<=s->limit && s->limit-s->used<=4);
    if (rows) bv_box(p,x,y,width,BR_NOTICE_H,14,BR_PANEL,BR_BG);
    else bv_fill(p,x,y,width,BR_NOTICE_H,BR_PANEL);
    bv_box(p,x+18,y+15,24,24,12,BR_GOLD,BR_PANEL);
    bv_text(p,x+18,y+27,24,18,"!",BR_BG,BR_GOLD,2);
    bv_text(p,x+51,y+27,width-69,21,pool?"Graphics allocation failed":"Video did not start",
            BR_GOLD,BR_PANEL,0);
    bv_pool(p,s,x+18,y+61,width-36);
    bv_text(p,x+18,y+108,width-36,17,tight?"Try a host with a higher graphics limit.":
            "Try a different host game.",BR_WHITE,BR_PANEL,0);
    bv_text(p,x+18,y+133,width-36,16,"Hold R as you open it, then retry in BreRun.",BR_DIM,BR_PANEL,0);
}
