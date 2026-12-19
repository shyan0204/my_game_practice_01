/* marker.h - 小型標記視窗（L2 功能） */
#ifndef MARKER_H
#define MARKER_H

/* 標記視窗的兩種模式 */
#define MARKER_MODE_DRAG    0  /* 拖曳模式：接收滑鼠事件，可拖曳移動 */
#define MARKER_MODE_THROUGH 1  /* 穿透模式：點擊落到後面的視窗 */

void marker_init(void);           /* 啟動標記執行緒並建立視窗，程式啟動時呼叫一次 */
int  marker_ready(void);          /* 1＝視窗已建立可用，0＝尚未或失敗 */
int  marker_mode(void);           /* 目前模式（MARKER_MODE_*） */
void marker_set_through(int on);  /* on!=0 設為穿透，0 設為拖曳 */
int  marker_pos(int *x, int *y);  /* 取得視窗中心座標；0＝未就緒，1＝成功 */
int  marker_move_to(int x, int y);/* 把標記移到 (x, y) 中心；1＝成功，0＝失敗／逾時 */
int  marker_show(int visible);    /* 面板僅在標記模式顯示，避免擋住錄製／重播 */
int  marker_set_mode_checked(int through); /* 同步套用穿透；成功後才允許點擊 */
void marker_shutdown(void);      /* 關閉標記並等待視窗執行緒結束 */

#endif
