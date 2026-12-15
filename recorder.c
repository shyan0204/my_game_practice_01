/* recorder.c - 錄製、重播、存檔（組員 B） */
#include <stdio.h>
#include "app.h"

/* 提示：可以用這樣的結構存每一次點擊
 *
 *   typedef struct {
 *       int x, y;        滑鼠位置
 *       int button;      左鍵或右鍵
 *       int delay_ms;    距離上一次點擊多久
 *   } ClickEvent;
 *
 *   static ClickEvent events[1000];
 *   static int event_count = 0;
 *
 * 注意：只錄滑鼠，不要錄鍵盤，避免錄到別人的密碼。
 */

void recorder_record(void)
{
    /* TODO(組員 B) 1：用 key_pressed(VK_LBUTTON) 偵測點擊，
       用 GetCursorPos 取得位置，按 F6 結束錄製 */
    printf("錄製功能製作中\n");
}

void recorder_play(void)
{
    /* TODO(組員 B) 2：用 SetCursorPos 移動滑鼠，再呼叫 click_once，
       等待時用 wait_ms，這樣按 F8 才能緊急停止 */
    printf("重播功能製作中\n");
}

void recorder_save(void)
{
    /* TODO(組員 B) 3：用 fopen、fprintf 寫進 macro.rec */
    printf("存檔功能製作中\n");
}

void recorder_load(void)
{
    /* TODO(組員 B) 4：用 fscanf 讀回來，記得檢查筆數不能超過陣列大小 */
    printf("讀檔功能製作中\n");
}
