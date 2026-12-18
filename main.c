/* main.c - 選單、設定、整合（組長） */
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>
#include "app.h"

/* 讀一整行；讀不到就回傳 0 */
static int read_line(char *buf, int size)
{
    int i, c;
    fflush(stdout);
    if (!fgets(buf, size, stdin)) return 0;
    for (i = 0; buf[i]; i++)
        if (buf[i] == '\n') return 1;
    while ((c = getchar()) != '\n' && c != EOF) { }  /* 丟掉太長的部分 */
    return 1;
}

/* 讀整數，直到輸入落在範圍內；直接按 Enter 保留原本的值 */
static int ask_int(const char *prompt, int min, int max, int current)
{
    char buf[32], *end;
    long v;
    while (1) {
        printf("%s（%d 到 %d，目前 %d）：", prompt, min, max, current);
        if (!read_line(buf, sizeof buf) || buf[0] == '\n') return current;
        v = strtol(buf, &end, 10);
        if (end != buf && (*end == '\n' || *end == '\0') && v >= min && v <= max)
            return (int)v;
        printf("輸入不正確，請再試一次。\n");
    }
}

static void edit_settings(Settings *s)
{
    s->interval_ms = ask_int("間隔毫秒", MIN_INTERVAL_MS, MAX_INTERVAL_MS, s->interval_ms);
    s->button = ask_int("按鍵 0=左鍵 1=右鍵", 0, 1, s->button);
    s->count = ask_int("總共點幾下", 1, MAX_CLICKS, s->count);
    s->double_click = ask_int("雙擊模式 0=否 1=是", 0, 1, s->double_click);
    s->double_click_gap_ms = ask_int("雙擊間隔毫秒", MIN_INTERVAL_MS, MAX_INTERVAL_MS, s->double_click_gap_ms);
}

static void click_mode(const Settings *s)
{
    printf("\n把滑鼠移到要點的位置。\n");
    printf("F6 開始/停止　F8 回主選單\n");
    fflush(stdout);

    key_pressed(VK_F6);     /* 先讀一次，忽略進來之前按的 */
    key_pressed(VK_F8);
    while (!key_pressed(VK_F8)) {
        if (key_pressed(VK_F6)) {
            int n;
            printf("開始連點……\n");
            fflush(stdout);
            n = clicker_run(s);
            printf("停止，共點了 %d 下。F6 再來一次，F8 回主選單\n", n);
            fflush(stdout);
        }
        Sleep(10);
    }
    FlushConsoleInputBuffer(GetStdHandle(STD_INPUT_HANDLE));
}

static void show_menu(const Settings *s)
{
    /* TODO(組長)：改成你們自己的名稱和畫面 */
    printf("\n===== 滑鼠自動化小幫手 =====\n");
    printf("[1] 連點設定：間隔 %d 毫秒、%s、%d 下\n", s->interval_ms,
           s->button == BUTTON_RIGHT ? "右鍵" : "左鍵", s->count);
    printf("[2] 開始連點模式\n");
    printf("[3] 錄製滑鼠動作\n");
    printf("[4] 重播\n");
    printf("[5] 存檔\n");
    printf("[6] 讀檔\n");
    printf("[q] 離開\n");
    printf("請選擇：");
}

int main(void)
{
    Settings s = {100, BUTTON_LEFT, 50};
    char buf[16];

    SetConsoleOutputCP(CP_UTF8);    /* 讓中文正常顯示 */
    SetProcessDPIAware();           /* 螢幕縮放時，滑鼠座標才會準 */

    while (1) {
        show_menu(&s);
        if (!read_line(buf, sizeof buf)) break;
        switch (buf[0]) {
        case '1': edit_settings(&s); break;
        case '2': click_mode(&s);    break;
        case '3': recorder_record(); break;
        case '4': recorder_play();   break;
        case '5': recorder_save();   break;
        case '6': recorder_load();   break;
        case 'q':
        case 'Q': return 0;
        default:  printf("沒有這個選項。\n"); break;
        }
    }
    return 0;
}
