/*
 *  ReactOS
 *  Copyright (C) 2004 ReactOS Team
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License along
 *  with this program; if not, write to the Free Software Foundation, Inc.,
 *  51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.
 */
/*
 *
 * PROJECT:         ReactOS Software Control Panel
 * FILE:            dll/cpl/joy/joy.c
 * PURPOSE:         ReactOS Software Control Panel
 * PROGRAMMER:      Dmitry Chapyshev (lentind@yandex.ru)
 * UPDATE HISTORY:
 *    10-18-2007  Created
 *    05-18-2020  Updated (init of dialog and combobox)
 */

#include "joy.h"

#define NUM_APPLETS    (1)

LONG CALLBACK SystemApplet(HWND hwnd, UINT uMsg, LPARAM lParam1, LPARAM lParam2);
HINSTANCE hApplet = 0;

/* Applets */

APPLET Applets[NUM_APPLETS] =
{
    {IDI_CPLSYSTEM, IDS_CPLSYSTEMNAME, IDS_CPLSYSTEMDESCRIPTION, SystemApplet}
};

VOID
AddColumns(HWND hList)
{
    LV_COLUMN dummy;
    RECT rect;
    int Size;
    TCHAR szBuf[256];

    GetClientRect(hList, &rect);
    Size = rect.right - rect.left - 250;

    LoadString(hApplet, IDS_STATUS, szBuf, sizeof(szBuf) / sizeof(TCHAR));

    ZeroMemory(&dummy, sizeof(LV_COLUMN));
    dummy.mask     = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
    dummy.iSubItem = 0;
    dummy.pszText  = (LPTSTR)szBuf;
    dummy.cx       = Size;
    (void)ListView_InsertColumn(hList, 0, &dummy);

    GetClientRect(hList, &rect);

    LoadString(hApplet, IDS_CONTROLLER, szBuf, sizeof(szBuf) / sizeof(TCHAR));

    ZeroMemory(&dummy, sizeof(LV_COLUMN));
    dummy.mask     = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
    dummy.iSubItem = 0;
    dummy.pszText  = (LPTSTR)szBuf;
    dummy.cx       = rect.right - rect.left - Size;
    (void)ListView_InsertColumn(hList, 0, &dummy);
}

/* The joysticks that winmm has (on the Dreamcast, its controllers): one
   row each, with the joystick number as the item's data */
static VOID
FillControllerList(HWND hList)
{
    UINT Count = joyGetNumDevs(), Id, Selected = (UINT)-1;
    INT Index = ListView_GetNextItem(hList, -1, LVNI_SELECTED);
    WCHAR szStatus[64];
    JOYCAPSW Caps;
    LVITEMW Item;

    if (Index >= 0)
    {
        ZeroMemory(&Item, sizeof(Item));
        Item.mask = LVIF_PARAM;
        Item.iItem = Index;
        if (ListView_GetItem(hList, &Item))
            Selected = (UINT)Item.lParam;
    }

    LoadStringW(hApplet, IDS_OK, szStatus, _countof(szStatus));
    SendMessageW(hList, WM_SETREDRAW, FALSE, 0);
    (void)ListView_DeleteAllItems(hList);
    for (Id = 0; Id < Count; Id++)
    {
        if (joyGetDevCapsW(Id, &Caps, sizeof(Caps)) != JOYERR_NOERROR)
            continue;

        ZeroMemory(&Item, sizeof(Item));
        Item.mask = LVIF_TEXT | LVIF_PARAM | LVIF_STATE;
        Item.iItem = ListView_GetItemCount(hList);
        Item.pszText = Caps.szPname;
        Item.lParam = Id;
        if (Id == Selected)
        {
            Item.state = LVIS_SELECTED | LVIS_FOCUSED;
            Item.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
        }
        Index = (INT)SendMessageW(hList, LVM_INSERTITEMW, 0, (LPARAM)&Item);
        if (Index >= 0)
        {
            Item.mask = LVIF_TEXT;
            Item.iItem = Index;
            Item.iSubItem = 1;
            Item.pszText = szStatus;
            SendMessageW(hList, LVM_SETITEMTEXTW, Index, (LPARAM)&Item);
        }
    }
    SendMessageW(hList, WM_SETREDRAW, TRUE, 0);
}

/* The joystick number of the selected row, or -1 */
static UINT
GetSelectedController(HWND hList)
{
    INT Index = ListView_GetNextItem(hList, -1, LVNI_SELECTED);
    LVITEMW Item;

    if (Index < 0)
        return (UINT)-1;
    ZeroMemory(&Item, sizeof(Item));
    Item.mask = LVIF_PARAM;
    Item.iItem = Index;
    if (!ListView_GetItem(hList, &Item))
        return (UINT)-1;
    return (UINT)Item.lParam;
}

/* The test page of a controller: what joyGetPosEx reads, 20 times a second */
#define TEST_TIMER      1
#define TEST_PERIOD     50
#define TEST_BUTTONS    10

static UINT TestId;
static JOYINFOEX TestInfo;
static BOOL TestConnected;

static VOID
ReadTestController(HWND hwndDlg, BOOL Redraw)
{
    WCHAR szFormat[64], szText[64];
    JOYINFOEX Previous = TestInfo;
    BOOL WasConnected = TestConnected;

    ZeroMemory(&TestInfo, sizeof(TestInfo));
    TestInfo.dwSize = sizeof(TestInfo);
    TestInfo.dwFlags = JOY_RETURNALL;
    TestConnected = (joyGetPosEx(TestId, &TestInfo) == JOYERR_NOERROR);
    if (!TestConnected)
    {
        ZeroMemory(&TestInfo, sizeof(TestInfo));
        TestInfo.dwXpos = TestInfo.dwYpos = 0x8000;
        TestInfo.dwPOV = JOY_POVCENTERED;
        LoadStringW(hApplet, IDS_NOT_CONNECTED, szText, _countof(szText));
    }
    else if (TestInfo.dwPOV == JOY_POVCENTERED)
    {
        LoadStringW(hApplet, IDS_POV_CENTERED, szText, _countof(szText));
    }
    else
    {
        LoadStringW(hApplet, IDS_POV_DEGREES, szFormat, _countof(szFormat));
        wsprintfW(szText, szFormat, TestInfo.dwPOV / 100);
    }

    /* Only what changed is drawn again (20 times a second, every control
       flickered) */
    if (Redraw || (TestConnected != WasConnected) || (TestInfo.dwPOV != Previous.dwPOV))
        SetDlgItemTextW(hwndDlg, IDC_TEST_POV, szText);
    if (Redraw || (TestInfo.dwZpos >> 8) != (Previous.dwZpos >> 8))
        SendDlgItemMessageW(hwndDlg, IDC_TEST_Z, PBM_SETPOS, TestInfo.dwZpos >> 8, 0);
    if (Redraw || (TestInfo.dwRpos >> 8) != (Previous.dwRpos >> 8))
        SendDlgItemMessageW(hwndDlg, IDC_TEST_R, PBM_SETPOS, TestInfo.dwRpos >> 8, 0);
    if (Redraw || (TestConnected != WasConnected) ||
        (TestInfo.dwXpos != Previous.dwXpos) || (TestInfo.dwYpos != Previous.dwYpos))
    {
        InvalidateRect(GetDlgItem(hwndDlg, IDC_TEST_XY), NULL, FALSE);
    }
    if (Redraw || (TestInfo.dwButtons != Previous.dwButtons))
        InvalidateRect(GetDlgItem(hwndDlg, IDC_TEST_BUTTONS), NULL, FALSE);
}

/* Draws an owner-drawn control off the screen first, then copies it in
   one go: the background never shows alone between the two steps */
static VOID
DrawBuffered(LPDRAWITEMSTRUCT Draw, VOID (*Drawer)(LPDRAWITEMSTRUCT))
{
    LONG Width = Draw->rcItem.right - Draw->rcItem.left;
    LONG Height = Draw->rcItem.bottom - Draw->rcItem.top;
    DRAWITEMSTRUCT Buffered = *Draw;
    HDC hMemory = CreateCompatibleDC(Draw->hDC);
    HBITMAP hBitmap = CreateCompatibleBitmap(Draw->hDC, Width, Height);
    HGDIOBJ hOldBitmap, hOldFont;

    if (!hMemory || !hBitmap)
    {
        if (hBitmap)
            DeleteObject(hBitmap);
        if (hMemory)
            DeleteDC(hMemory);
        Drawer(Draw);
        return;
    }

    hOldBitmap = SelectObject(hMemory, hBitmap);
    hOldFont = SelectObject(hMemory, GetCurrentObject(Draw->hDC, OBJ_FONT));
    Buffered.hDC = hMemory;
    SetRect(&Buffered.rcItem, 0, 0, Width, Height);
    Drawer(&Buffered);
    BitBlt(Draw->hDC, Draw->rcItem.left, Draw->rcItem.top, Width, Height,
           hMemory, 0, 0, SRCCOPY);

    SelectObject(hMemory, hOldFont);
    SelectObject(hMemory, hOldBitmap);
    DeleteObject(hBitmap);
    DeleteDC(hMemory);
}

/* The stick: a cross in a square, the axes' center lines behind it */
static VOID
DrawTestAxes(LPDRAWITEMSTRUCT Draw)
{
    RECT Box = Draw->rcItem;
    HDC hdc = Draw->hDC;
    LONG Width = Box.right - Box.left - 1, Height = Box.bottom - Box.top - 1;
    LONG X = Box.left + (LONG)((TestInfo.dwXpos * Width) / 0xFFFF);
    LONG Y = Box.top + (LONG)((TestInfo.dwYpos * Height) / 0xFFFF);
    HPEN hGray = CreatePen(PS_DOT, 1, GetSysColor(COLOR_GRAYTEXT));
    HPEN hCross = CreatePen(PS_SOLID, 3, RGB(0xC0, 0, 0));
    HGDIOBJ hOld;

    FillRect(hdc, &Box, GetSysColorBrush(COLOR_WINDOW));
    FrameRect(hdc, &Box, GetSysColorBrush(COLOR_WINDOWFRAME));

    hOld = SelectObject(hdc, hGray);
    MoveToEx(hdc, Box.left + Width / 2, Box.top, NULL);
    LineTo(hdc, Box.left + Width / 2, Box.bottom);
    MoveToEx(hdc, Box.left, Box.top + Height / 2, NULL);
    LineTo(hdc, Box.right, Box.top + Height / 2);

    if (TestConnected)
    {
        SelectObject(hdc, hCross);
        MoveToEx(hdc, X - 6, Y, NULL);
        LineTo(hdc, X + 7, Y);
        MoveToEx(hdc, X, Y - 6, NULL);
        LineTo(hdc, X, Y + 7);
    }

    SelectObject(hdc, hOld);
    DeleteObject(hGray);
    DeleteObject(hCross);
}

/* The buttons: numbered circles, filled while held */
static VOID
DrawTestButtons(LPDRAWITEMSTRUCT Draw)
{
    RECT Box = Draw->rcItem, Cell;
    HDC hdc = Draw->hDC;
    LONG Width = (Box.right - Box.left) / TEST_BUTTONS;
    LONG Size = min(Width - 4, Box.bottom - Box.top - 2);
    HBRUSH hHeld = CreateSolidBrush(RGB(0xC0, 0, 0));
    HGDIOBJ hOldBrush, hOldPen;
    WCHAR szNumber[4];
    UINT i;

    FillRect(hdc, &Box, GetSysColorBrush(COLOR_BTNFACE));
    hOldPen = SelectObject(hdc, GetStockObject(BLACK_PEN));
    hOldBrush = SelectObject(hdc, GetStockObject(WHITE_BRUSH));
    SetBkMode(hdc, TRANSPARENT);

    for (i = 0; i < TEST_BUTTONS; i++)
    {
        BOOL Held = (TestInfo.dwButtons & (1UL << i)) != 0;

        Cell.left = Box.left + (LONG)i * Width + (Width - Size) / 2;
        Cell.top = Box.top + (Box.bottom - Box.top - Size) / 2;
        Cell.right = Cell.left + Size;
        Cell.bottom = Cell.top + Size;
        SelectObject(hdc, Held ? (HGDIOBJ)hHeld : GetStockObject(WHITE_BRUSH));
        Ellipse(hdc, Cell.left, Cell.top, Cell.right, Cell.bottom);
        SetTextColor(hdc, Held ? RGB(0xFF, 0xFF, 0xFF) : GetSysColor(COLOR_WINDOWTEXT));
        wsprintfW(szNumber, L"%u", i + 1);
        DrawTextW(hdc, szNumber, -1, &Cell, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    SelectObject(hdc, hOldBrush);
    SelectObject(hdc, hOldPen);
    DeleteObject(hHeld);
}

INT_PTR CALLBACK
TestPageProc(HWND hwndDlg, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
    switch (uMsg)
    {
        case WM_INITDIALOG:
        {
            JOYCAPSW Caps;

            TestId = (UINT)lParam;
            if (joyGetDevCapsW(TestId, &Caps, sizeof(Caps)) == JOYERR_NOERROR)
                SetWindowTextW(hwndDlg, Caps.szPname);
            SendDlgItemMessageW(hwndDlg, IDC_TEST_Z, PBM_SETRANGE32, 0, 255);
            SendDlgItemMessageW(hwndDlg, IDC_TEST_R, PBM_SETRANGE32, 0, 255);
            ReadTestController(hwndDlg, TRUE);
            SetTimer(hwndDlg, TEST_TIMER, TEST_PERIOD, NULL);
            return TRUE;
        }

        case WM_TIMER:
            if (wParam == TEST_TIMER)
                ReadTestController(hwndDlg, FALSE);
            break;

        case WM_DRAWITEM:
        {
            LPDRAWITEMSTRUCT Draw = (LPDRAWITEMSTRUCT)lParam;

            if (wParam == IDC_TEST_XY)
                DrawBuffered(Draw, DrawTestAxes);
            else if (wParam == IDC_TEST_BUTTONS)
                DrawBuffered(Draw, DrawTestButtons);
            else
                break;
            return TRUE;
        }

        case WM_COMMAND:
            if (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL)
            {
                KillTimer(hwndDlg, TEST_TIMER);
                EndDialog(hwndDlg, LOWORD(wParam));
            }
            break;
    }
    return FALSE;
}

INT_PTR CALLBACK
AdvancedPageProc(HWND hwndDlg, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
    UNREFERENCED_PARAMETER(lParam);

    switch (uMsg)
    {
        case WM_INITDIALOG:
        {
            WCHAR szBuf[256];
            HWND hComboHwnd = GetDlgItem(hwndDlg,IDC_PREFERRED_DEV_COMBO);

            LoadStringW(hApplet, IDS_NONE, szBuf, _countof(szBuf));
            SendMessageW(hComboHwnd, CB_ADDSTRING, 0, (LPARAM)szBuf);
            SendMessageW(hComboHwnd, CB_SETCURSEL, 0, (LPARAM)NULL);
            break;
        }

        case WM_COMMAND:
            switch (LOWORD(wParam))
            {
                case IDOK:
                    EndDialog(hwndDlg,LOWORD(wParam));
                    break;

                case IDCANCEL:
                    EndDialog(hwndDlg,LOWORD(wParam));
                    break;
            }
            break;

        case WM_NOTIFY:
            break;

        case WM_SYSCOMMAND:
            switch (LOWORD(wParam))
            {
                case SC_CONTEXTHELP:
                    // Not implemented yet
                    break;
            }
            break;
    }
    return 0;
}

INT_PTR CALLBACK
CustomPageProc(HWND hwndDlg, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
    UNREFERENCED_PARAMETER(lParam);

    switch (uMsg)
    {
        case WM_INITDIALOG:
        {
            WCHAR szBuf[2];
            HWND hComboHwnd;
            szBuf[1] = UNICODE_NULL;

            CheckDlgButton(hwndDlg, IDC_JOYSTICK_RADIO, BST_CHECKED);

            hComboHwnd = GetDlgItem(hwndDlg, IDC_AXES_COMBO);
            szBuf[0] = L'2';
            SendMessageW(hComboHwnd, CB_ADDSTRING, 0, (LPARAM)szBuf);
            szBuf[0] = L'3';
            SendMessageW(hComboHwnd, CB_ADDSTRING, 0, (LPARAM)szBuf);
            szBuf[0] = L'4';
            SendMessageW(hComboHwnd, CB_ADDSTRING, 0, (LPARAM)szBuf);
            SendMessageW(hComboHwnd, CB_SETCURSEL, 0, 0);

            hComboHwnd = GetDlgItem(hwndDlg, IDC_BUTTONS_COMBO);
            szBuf[0] = L'0';
            SendMessageW(hComboHwnd, CB_ADDSTRING, 0, (LPARAM)szBuf);
            szBuf[0] = L'1';
            SendMessageW(hComboHwnd, CB_ADDSTRING, 0, (LPARAM)szBuf);
            szBuf[0] = L'2';
            SendMessageW(hComboHwnd, CB_ADDSTRING, 0, (LPARAM)szBuf);
            szBuf[0] = L'3';
            SendMessageW(hComboHwnd, CB_ADDSTRING, 0, (LPARAM)szBuf);
            szBuf[0] = L'4';
            SendMessageW(hComboHwnd, CB_ADDSTRING, 0, (LPARAM)szBuf);
            SendMessageW(hComboHwnd, CB_SETCURSEL, 4, 0);

            break;
        }

        case WM_COMMAND:
            switch (LOWORD(wParam))
            {
                case IDOK:
                    EndDialog(hwndDlg,LOWORD(wParam));
                    break;

                case IDCANCEL:
                    EndDialog(hwndDlg,LOWORD(wParam));
                    break;
            }
            break;

        case WM_NOTIFY:
            break;

        case WM_SYSCOMMAND:
            switch (LOWORD(wParam))
            {
                case SC_CONTEXTHELP:
                    // Not implemented yet
                    break;
            }
            break;
    }
    return 0;
}

INT_PTR CALLBACK
AddPageProc(HWND hwndDlg, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
    UNREFERENCED_PARAMETER(lParam);

    switch (uMsg)
    {
        case WM_INITDIALOG:
            break;

        case WM_COMMAND:
            switch (LOWORD(wParam))
            {
                case IDC_CUSTOM_BUTTON:
                    DialogBox(hApplet,
                              MAKEINTRESOURCE(IDD_CUSTOM),
                              hwndDlg,
                              CustomPageProc);
                    break;

                case IDOK:
                    EndDialog(hwndDlg,LOWORD(wParam));
                    break;

                case IDCANCEL:
                    EndDialog(hwndDlg,LOWORD(wParam));
                    break;
            }
            break;

        case WM_NOTIFY:
            break;

        case WM_SYSCOMMAND:
            switch (LOWORD(wParam))
            {
                case SC_CONTEXTHELP:
                    // Not implemented yet
                    break;
            }
            break;
    }
    return 0;
}

/* Property page dialog callback */
INT_PTR CALLBACK
MainPageProc(HWND hwndDlg, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
    static HICON s_hIcon = NULL, s_hIconSm = NULL;
    UNREFERENCED_PARAMETER(lParam);

    switch (uMsg)
    {
        case WM_INITDIALOG:
            AddColumns(GetDlgItem(hwndDlg, IDC_CONTROLLER_LIST));
            (void)ListView_SetExtendedListViewStyle(GetDlgItem(hwndDlg, IDC_CONTROLLER_LIST),
                                                    LVS_EX_FULLROWSELECT);
            FillControllerList(GetDlgItem(hwndDlg, IDC_CONTROLLER_LIST));
            /* Controllers come and go: look again every two seconds */
            SetTimer(hwndDlg, 1, 2000, NULL);
            s_hIcon = LoadIconW(hApplet, MAKEINTRESOURCEW(IDI_CPLSYSTEM));
            s_hIconSm = (HICON)LoadImageW(hApplet, MAKEINTRESOURCEW(IDI_CPLSYSTEM),
                                          IMAGE_ICON,
                                          GetSystemMetrics(SM_CXSMICON),
                                          GetSystemMetrics(SM_CYSMICON), 0);
            SendMessageW(hwndDlg, WM_SETICON, ICON_BIG, (LPARAM)s_hIcon);
            SendMessageW(hwndDlg, WM_SETICON, ICON_SMALL, (LPARAM)s_hIconSm);
            break;

        case WM_COMMAND:
            switch (LOWORD(wParam))
            {
                case IDC_ADD_BUTTON:
                    DialogBox(hApplet,
                              MAKEINTRESOURCE(IDD_ADD),
                              hwndDlg,
                              AddPageProc);
                    break;

                case IDC_ADVANCED_BUTTON:
                    DialogBox(hApplet,
                              MAKEINTRESOURCE(IDD_ADVANCED),
                              hwndDlg,
                              AdvancedPageProc);
                    break;

                case IDC_PROPERTIES_BUTTON:
                {
                    UINT Id = GetSelectedController(GetDlgItem(hwndDlg, IDC_CONTROLLER_LIST));

                    if (Id != (UINT)-1)
                        DialogBoxParamW(hApplet, MAKEINTRESOURCEW(IDD_TEST), hwndDlg,
                                        TestPageProc, Id);
                    break;
                }

                case IDOK:
                case IDCANCEL:
                    KillTimer(hwndDlg, 1);
                    DestroyIcon(s_hIcon);
                    DestroyIcon(s_hIconSm);
                    EndDialog(hwndDlg,LOWORD(wParam));
                    break;
            }
            break;

        case WM_TIMER:
            if (wParam == 1)
                FillControllerList(GetDlgItem(hwndDlg, IDC_CONTROLLER_LIST));
            break;

        case WM_NOTIFY:
        {
            LPNMHDR Header = (LPNMHDR)lParam;

            if (Header->idFrom != IDC_CONTROLLER_LIST)
                break;
            if (Header->code == LVN_ITEMCHANGED)
            {
                EnableWindow(GetDlgItem(hwndDlg, IDC_PROPERTIES_BUTTON),
                             ListView_GetSelectedCount(Header->hwndFrom) != 0);
            }
            else if (Header->code == NM_DBLCLK)
            {
                PostMessageW(hwndDlg, WM_COMMAND, IDC_PROPERTIES_BUTTON, 0);
            }
            break;
        }

        case WM_SYSCOMMAND:
            switch (LOWORD(wParam))
            {
                case SC_CLOSE:
                    KillTimer(hwndDlg, 1);
                    DestroyIcon(s_hIcon);
                    DestroyIcon(s_hIconSm);
                    EndDialog(hwndDlg,LOWORD(wParam));
                    break;

                case SC_CONTEXTHELP:
                    // Not implemented yet
                    break;
            }
            break;
    }
    return 0;
}

/* First Applet */
LONG CALLBACK
SystemApplet(HWND hwnd, UINT uMsg, LPARAM lParam1, LPARAM lParam2)
{
    UNREFERENCED_PARAMETER(uMsg);
    UNREFERENCED_PARAMETER(lParam1);
    UNREFERENCED_PARAMETER(lParam2);

    DialogBox(hApplet,
              MAKEINTRESOURCE(IDD_PROPPAGEMAIN),
              hwnd,
              MainPageProc);

    return (LONG)TRUE;
}

/* Control Panel Callback */
LONG CALLBACK
CPlApplet(HWND hwndCPl, UINT uMsg, LPARAM lParam1, LPARAM lParam2)
{
    CPLINFO *CPlInfo;
    UINT i = (UINT)lParam1;
    UNREFERENCED_PARAMETER(hwndCPl);

    switch (uMsg)
    {
        case CPL_INIT:
            return TRUE;

        case CPL_GETCOUNT:
            return NUM_APPLETS;

        case CPL_INQUIRE:
            if (i < NUM_APPLETS)
            {
                CPlInfo = (CPLINFO*)lParam2;
                CPlInfo->lData = 0;
                CPlInfo->idIcon = Applets[i].idIcon;
                CPlInfo->idName = Applets[i].idName;
                CPlInfo->idInfo = Applets[i].idDescription;
            }
            else
            {
                return TRUE;
            }
            break;

        case CPL_DBLCLK:
            if (i < NUM_APPLETS)
                Applets[i].AppletProc(hwndCPl, uMsg, lParam1, lParam2);
            else
                return TRUE;
            break;
    }

    return FALSE;
}

BOOL WINAPI
DllMain(HINSTANCE hinstDLL, DWORD dwReason, LPVOID lpvReserved)
{
    UNREFERENCED_PARAMETER(lpvReserved);

    switch (dwReason)
    {
        case DLL_PROCESS_ATTACH:
        case DLL_THREAD_ATTACH:
            CoInitialize(NULL);
            hApplet = hinstDLL;
            break;
    }

    return TRUE;
}
