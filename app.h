/* app.h - 三個人共用的約定。要改這個檔案之前，先在群組講一聲！ */
#ifndef APP_H
#define APP_H

#define MIN_INTERVAL_MS 20      /* 最短間隔，避免滑鼠失控 */
#define MAX_INTERVAL_MS 60000
#define MAX_CLICKS      10000   /* 一次最多點幾下 */

#define BUTTON_LEFT  0
#define BUTTON_RIGHT 1

typedef struct {
    int interval_ms;    /* 每次點擊間隔幾毫秒 */
    int button;         /* BUTTON_LEFT 或 BUTTON_RIGHT */
    int count;          /* 總共點幾下 */
    int double_click;   /* 1=雙擊模式（每一下是兩連擊），0=一般單擊 */
    int double_click_gap_ms; /* 雙擊模式下，兩下之間的間隔（毫秒） */
} Settings;

/* hotkey.c（組長） */
int key_pressed(int vk);        /* 這個鍵剛被按下時回傳 1 */
int wait_ms(int ms);            /* 等待；中途按 F6 或 F8 會提早結束並回傳 1 */

/* clicker.c（組員 A） */
void click_once(int button);            /* 在滑鼠目前位置點一下 */
int  clicker_run(const Settings *s);    /* 連點，回傳實際點了幾下 */

/* recorder.c（組員 B） */
void recorder_record(void);     /* 錄製滑鼠點擊 */
void recorder_play(void);       /* 重播 */
void recorder_save(void);       /* 存檔 */
void recorder_load(void);       /* 讀檔 */

#endif
