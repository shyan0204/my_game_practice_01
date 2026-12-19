/* marker.c - 小型標記視窗（L2 功能）
 *
 * 用獨立執行緒開一個永遠在最上層、半透明的小方塊：
 *  - 拖曳模式（預設）：可以按住拖曳移動，點擊被視窗吃掉
 *  - 穿透模式：加上 WS_EX_TRANSPARENT，滑鼠點擊直接穿透到後面的視窗
 * 兩種模式用 F9 切換。主程式用 marker_pos() 讀取視窗中心座標，
 * 固定點連點模式就把滑鼠移去那裡再點。
 *
 * 注意：本檔需要加入編譯命令，例如：
 *   gcc -Wall -Wextra main.c clicker.c recorder.c hotkey.c marker.c -luser32
 */
#include <windows.h>
#include <stdio.h>
#include "marker.h"

#define MARKER_SIZE_W 24   /* 小方塊寬高（像素） */
#define MARKER_SIZE_H 24
#define MARKER_CLASS "MarkerHelperWindow"

#define WM_MARKER_UPDATE (WM_APP + 1)  /* 通知視窗執行緒重新套用穿透樣式 */
#define WM_MARKER_MOVE (WM_APP + 2)    /* 通知視窗執行緒把標記移到指定中心座標 */

/* 共享狀態：主執行緒讀、視窗執行緒寫，都是 volatile 的整數，
 * 32 位元的讀寫在 Windows 上是原子的，不會讀到寫一半的值。 */
static volatile LONG g_x, g_y;        /* 目前中心座標 */
static volatile LONG g_mode;          /* MARKER_MODE_DRAG / MARKER_MODE_THROUGH */
static volatile LONG g_ready;         /* 1＝視窗建立完成 */
static HANDLE g_hwnd_ready;           /* 事件：標記視窗已建立 */
static HANDLE g_move_done;            /* 事件：標記移動完成（自動重置） */
static HWND g_hwnd;                   /* 標記視窗（建立後唯讀） */

/* 依目前模式套用／移除「點擊穿透」 */
static void apply_through(HWND hwnd)
{
    LONG_PTR ex = GetWindowLongPtr(hwnd, GWL_EXSTYLE);

    if (g_mode == MARKER_MODE_THROUGH)
        ex |= WS_EX_TRANSPARENT;
    else
        ex &= ~WS_EX_TRANSPARENT;
    SetWindowLongPtr(hwnd, GWL_EXSTYLE, ex);
    /* 補上 SWP 旗標，樣式變更才會立刻生效 */
    SetWindowPos(hwnd, NULL, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

/* 讓視窗以 (x, y) 為中心 */
static void move_to_center(HWND hwnd, int x, int y)
{
    SetWindowPos(hwnd, NULL,
                 x - MARKER_SIZE_W / 2, y - MARKER_SIZE_H / 2, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    g_x = x;
    g_y = y;
}

static LRESULT CALLBACK marker_wndproc(HWND hwnd, UINT msg,
                                       WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_PAINT: {
        /* 半透明底色加一圈明顯的邊框，方便辨認位置 */
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        FillRect(hdc, &rc, (HBRUSH)(COLOR_HIGHLIGHT + 1));
        DrawEdge(hdc, &rc, BDR_SUNKENOUTER, BF_RECT);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN:
        /* 只有拖曳模式才接收滑鼠事件；按下左鍵開始拖曳並捕捉滑鼠 */
        if (g_mode == MARKER_MODE_DRAG)
            SetCapture(hwnd);
        return 0;
    case WM_MOUSEMOVE:
        /* 拖曳中：視窗跟隨滑鼠，並即時更新中心座標 */
        if ((wParam & MK_LBUTTON) && g_mode == MARKER_MODE_DRAG) {
            POINT pt;
            GetCursorPos(&pt);
            move_to_center(hwnd, pt.x, pt.y);
        }
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == hwnd)
            ReleaseCapture();
        return 0;
    case WM_MARKER_UPDATE:
        /* 模式剛被主執行緒改過，重新套用穿透／拖曳樣式 */
        apply_through(hwnd);
        return 0;
    case WM_MARKER_MOVE: {
        /* 主執行緒要求把標記移到 (x, y)：兩個座標打包在 wParam 裡 */
        int x = (short)((wParam >> 16) & 0xFFFF);
        int y = (short)(wParam & 0xFFFF);
        move_to_center(hwnd, x, y);
        if (g_move_done) SetEvent(g_move_done);
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(hwnd, msg, wParam, lParam);
}

/* 標記視窗的執行緒：建立視窗、跑訊息迴圈，結束時清掉 */
static DWORD WINAPI marker_thread(LPVOID arg)
{
    WNDCLASSEX wc;
    HWND hwnd;
    MSG msg;
    POINT pt;
    (void)arg;

    ZeroMemory(&wc, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = marker_wndproc;
    wc.hInstance = GetModuleHandle(NULL);
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = MARKER_CLASS;
    if (!RegisterClassEx(&wc)) {
        fprintf(stderr, "marker: RegisterClassEx failed (%lu)\n", GetLastError());
        return 1;
    }

    /* 永遠在最上層＋不工作列按鈕＋半透明；初始位置＝目前滑鼠位置 */
    GetCursorPos(&pt);
    hwnd = CreateWindowEx(
        WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TOOLWINDOW,
        MARKER_CLASS, "Marker", WS_POPUP | WS_VISIBLE,
        pt.x - MARKER_SIZE_W / 2, pt.y - MARKER_SIZE_H / 2,
        MARKER_SIZE_W, MARKER_SIZE_H,
        NULL, NULL, wc.hInstance, NULL);
    if (!hwnd) {
        fprintf(stderr, "marker: CreateWindowEx failed (%lu)\n", GetLastError());
        return 1;
    }
    SetLayeredWindowAttributes(hwnd, 0, 160, LWA_ALPHA); /* 約 63% 不透明 */
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

    g_mode = MARKER_MODE_DRAG;
    g_x = pt.x;
    g_y = pt.y;
    g_hwnd = hwnd;
    g_move_done = CreateEvent(NULL, FALSE, FALSE, NULL); /* 自動重置 */
    g_ready = 1;
    SetEvent(g_hwnd_ready);

    /* 訊息迴圈；視窗關閉（PostQuitMessage）後結束 */
    while (GetMessage(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    DestroyWindow(hwnd);
    UnregisterClass(MARKER_CLASS, wc.hInstance);
    g_ready = 0;
    return 0;
}

void marker_init(void)
{
    if (g_hwnd_ready) return;          /* 已啟動過就不重啟 */
    g_hwnd_ready = CreateEvent(NULL, TRUE, FALSE, NULL);
    if (!g_hwnd_ready) return;
    if (!CreateThread(NULL, 0, marker_thread, NULL, 0, NULL)) {
        CloseHandle(g_hwnd_ready);
        g_hwnd_ready = NULL;
    }
}

int marker_ready(void)
{
    return g_ready != 0 && g_hwnd_ready != NULL;
}

int marker_mode(void)
{
    return (int)g_mode;
}

void marker_set_through(int on)
{
    g_mode = on ? MARKER_MODE_THROUGH : MARKER_MODE_DRAG;
    /* 樣式變更必須在視窗執行緒做：PostMessage 送自訂訊息過去 */
    if (g_hwnd)
        PostMessage(g_hwnd, WM_MARKER_UPDATE, 0, 0);
}

int marker_pos(int *x, int *y)
{
    if (!marker_ready()) return 0;
    *x = (int)g_x;
    *y = (int)g_y;
    return 1;
}

int marker_move_to(int x, int y)
{
    DWORD wp;
    if (!marker_ready() || !g_hwnd || !g_move_done) return 0;
    /* 座標打包：高 16 位元＝x、低 16 位元＝y（以 short 解讀，支援負座標） */
    wp = ((DWORD)(WORD)(short)x << 16) | (WORD)(short)y;
    PostMessage(g_hwnd, WM_MARKER_MOVE, (WPARAM)wp, 0);
    /* 等視窗執行緒移動完成，(marker_pos) 才會立刻讀到新座標，
       避免主迴圈讀到舊位置又把點擊座標蓋回去 */
    return WaitForSingleObject(g_move_done, 500) == WAIT_OBJECT_0 ? 1 : 0;
}