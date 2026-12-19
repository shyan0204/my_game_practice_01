/* recorder.c - 錄製、重播、存檔（組員 B） */
#include <stdio.h>
#include <limits.h>
#include <stdlib.h>
#include <errno.h>
#include <ctype.h>
#include <windows.h>
#include "app.h"

#define MAX_EVENTS 1000

typedef struct {
    int x, y;        /* 點擊時的螢幕座標 */
    int button;      /* BUTTON_LEFT 或 BUTTON_RIGHT */
    int delay_ms;    /* 第一筆從開始錄製算起，其餘從上一次點擊算起 */
} ClickEvent;

/* 保留在記憶體中，後續供重播和存檔使用。只儲存滑鼠點擊。 */
static ClickEvent events[MAX_EVENTS];
static int event_count = 0;

void recorder_record(void)
{
    ULONGLONG previous_time;

    /* 每次錄製重新開始；先同步按鍵狀態，忽略進入前就按住的鍵。 */
    event_count = 0;
    key_pressed(VK_LBUTTON);
    key_pressed(VK_RBUTTON);
    key_pressed(VK_F6);
    key_pressed(VK_F8);

    printf("開始錄製滑鼠點擊，F6 結束，F8 緊急停止（最多 %d 筆）。\n",
           MAX_EVENTS);
    fflush(stdout);
    previous_time = GetTickCount64();

    while (event_count < MAX_EVENTS) {
        int button;

        if (key_pressed(VK_F6) || key_pressed(VK_F8)) break;

        /* 分別偵測兩個按鍵，按住不放只記一筆。 */
        for (button = BUTTON_LEFT; button <= BUTTON_RIGHT; button++) {
            int vk = button == BUTTON_LEFT ? VK_LBUTTON : VK_RBUTTON;
            POINT position;
            ULONGLONG now, delay;

            if (!key_pressed(vk)) continue;
            if (!GetCursorPos(&position)) {
                printf("無法取得滑鼠位置，已停止錄製。\n");
                goto finished;
            }

            now = GetTickCount64();
            delay = now - previous_time;
            /* delay_ms 使用 int，避免長時間等待後轉型溢位。 */
            if (delay > (ULONGLONG)INT_MAX) {
                printf("點擊間隔過長，已停止錄製。\n");
                goto finished;
            }

            events[event_count].x = position.x;
            events[event_count].y = position.y;
            events[event_count].button = button;
            events[event_count].delay_ms = (int)delay;
            event_count++;
            previous_time = now;

            if (event_count == MAX_EVENTS) break;
        }
        Sleep(1);  /* 避免迴圈持續佔滿 CPU */
    }

finished:
    if (event_count == MAX_EVENTS)
        printf("已達 %d 筆上限，自動停止。\n", MAX_EVENTS);
    printf("錄製結束，共 %d 筆滑鼠點擊。\n", event_count);
    fflush(stdout);
}

void recorder_play(void)
{
    int i, seconds;
    int done = 0;

    if (event_count == 0) {
        printf("目前沒有點擊紀錄，請先錄製。\n");
        return;
    }

    /* 同步按鍵狀態，後續由 wait_ms 偵測新按下的停止鍵。 */
    key_pressed(VK_F6);
    key_pressed(VK_F8);
    printf("準備重播 %d 筆點擊，請切換到目標視窗。F6 或 F8 可停止。\n",
           event_count);

    /* 倒數也使用可中斷的等待，不能直接 Sleep(3000)。 */
    for (seconds = 3; seconds > 0; seconds--) {
        printf("%d 秒……\n", seconds);
        fflush(stdout);
        if (wait_ms(1000)) goto stopped;
    }

    for (i = 0; i < event_count; i++) {
        /* 先還原時間差，再移動到錄製位置並點擊。 */
        if (wait_ms(events[i].delay_ms)) goto stopped;
        if (!SetCursorPos(events[i].x, events[i].y)) {
            printf("無法移動滑鼠，已停止重播，共執行 %d 筆。\n", done);
            fflush(stdout);
            return;
        }
        if (key_pressed(VK_F6) || key_pressed(VK_F8)) goto stopped;
        click_once(events[i].button);
        done++;
    }

    printf("重播完成，共執行 %d 筆點擊。\n", done);
    fflush(stdout);
    return;

stopped:
    printf("已中止重播，共執行 %d / %d 筆點擊。\n", done, event_count);
    fflush(stdout);
}

void recorder_save(void)
{
    FILE *file;
    char temp_path[MAX_PATH];
    int i;
    int write_failed = 0;

    /* 沒有紀錄時不開檔，避免清空先前已存好的 macro.rec。 */
    if (event_count == 0) {
        printf("目前沒有點擊紀錄，請先錄製再存檔。\n");
        return;
    }

    /* 在同一個資料夾建立獨立暫存檔，不先開啟或清空 macro.rec。 */
    if (GetTempFileNameA(".", "rec", 0, temp_path) == 0) {
        printf("無法建立存檔用暫存檔，原有 macro.rec 未變更（錯誤碼 %lu）。\n",
               (unsigned long)GetLastError());
        return;
    }
    file = fopen(temp_path, "w");
    if (file == NULL) {
        perror("無法開啟存檔用暫存檔，原有 macro.rec 未變更");
        DeleteFileA(temp_path);
        return;
    }

    /* 第一行是筆數，後面每行依序為 x、y、按鍵、時間差（毫秒）。 */
    if (fprintf(file, "%d\n", event_count) < 0) write_failed = 1;
    for (i = 0; i < event_count && !write_failed; i++) {
        if (fprintf(file, "%d %d %d %d\n",
                    events[i].x, events[i].y,
                    events[i].button, events[i].delay_ms) < 0)
            write_failed = 1;
    }

    /* fclose 會把緩衝區寫入檔案，也必須檢查是否成功。 */
    if (fclose(file) != 0) write_failed = 1;
    if (write_failed) {
        DeleteFileA(temp_path);
        printf("存檔失敗，原有 macro.rec 未變更，請重新存檔。\n");
    } else if (!MoveFileExA(temp_path, "macro.rec",
                            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DWORD error = GetLastError();

        DeleteFileA(temp_path);
        printf("無法替換 macro.rec，原檔未變更（錯誤碼 %lu）。\n",
               (unsigned long)error);
    } else {
        /* 同一磁碟內以新檔替換舊檔；不先刪除舊檔。 */
        printf("已儲存 %d 筆點擊到 macro.rec（覆寫舊檔）。\n", event_count);
    }
    fflush(stdout);
}

/* 讀取一行中的整數；使用 strtol 檢查溢位，避免壞檔中的超大數字。 */
static int read_record_line(FILE *file, int *values, int count)
{
    char line[256], *cursor, *end;
    size_t length = 0;
    int i, ch;

    /* 逐位元組讀取，避免 NUL 被當成字串結尾而隱藏後面的壞資料。 */
    while ((ch = fgetc(file)) != EOF && ch != '\n') {
        if (ch == '\0' || length >= sizeof line - 1) return 0;
        line[length++] = (char)ch;
    }
    if (ferror(file) || (ch == EOF && length == 0)) return 0;
    line[length] = '\0';
    cursor = line;
    for (i = 0; i < count; i++) {
        long value;

        while (isspace((unsigned char)*cursor)) cursor++;
        errno = 0;
        value = strtol(cursor, &end, 10);
        if (end == cursor || errno == ERANGE || value < INT_MIN || value > INT_MAX)
            return 0;
        if (*end != '\0' && !isspace((unsigned char)*end)) return 0;
        values[i] = (int)value;
        cursor = end;
    }
    while (isspace((unsigned char)*cursor)) cursor++;
    return *cursor == '\0';
}

void recorder_load(void)
{
    FILE *file;
    ClickEvent loaded[MAX_EVENTS];
    int count, i, ch;

    /* 二進位模式保留原始位元組，Windows 的 Ctrl+Z 也不能隱藏尾端資料。 */
    file = fopen("macro.rec", "rb");
    if (file == NULL) {
        perror("無法開啟 macro.rec 讀檔");
        return;
    }

    /* 全部讀到暫存陣列，失敗時保留原本的紀錄。 */
    if (!read_record_line(file, &count, 1) || count < 0 || count > MAX_EVENTS)
        goto invalid_file;

    for (i = 0; i < count; i++) {
        int fields[4];

        if (!read_record_line(file, fields, 4)) goto invalid_file;
        if (fields[2] != BUTTON_LEFT && fields[2] != BUTTON_RIGHT)
            goto invalid_file;
        if (fields[3] < 0) goto invalid_file;

        loaded[i].x = fields[0];
        loaded[i].y = fields[1];
        loaded[i].button = fields[2];
        loaded[i].delay_ms = fields[3];
    }

    /* 宣告筆數以外只允許空白，避免忽略多出的資料。 */
    while ((ch = fgetc(file)) != EOF) {
        if (!isspace((unsigned char)ch)) goto invalid_file;
    }
    if (ferror(file)) goto invalid_file;
    if (fclose(file) != 0) {
        printf("關閉讀取檔案失敗，保留原有紀錄。\n");
        return;
    }

    for (i = 0; i < count; i++) events[i] = loaded[i];
    event_count = count;
    printf("已從 macro.rec 載入 %d 筆點擊。\n", event_count);
    fflush(stdout);
    return;

invalid_file:
    fclose(file);
    printf("macro.rec 格式錯誤或讀取失敗，保留原有紀錄。\n");
    fflush(stdout);
}
