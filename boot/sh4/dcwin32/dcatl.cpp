/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     C++ and ATL test DLL, loaded by dcwin32
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

/*
 * What explorer, shell32 and browseui take from the C++ runtime and ATL:
 * global constructors (run before DllMain), local static objects (their
 * guards and __cxa_atexit), virtual calls, operator new and delete,
 * CString, CSimpleArray, CComPtr and a CWindowImpl window, which reaches
 * its message map through the SH-4 thunk of atlwin.h. DcAtlTest creates
 * the window in dcwin32's window and shows the results in it; a click
 * goes through the message map.
 */

#include <windows.h>
#include <atlbase.h>
#include <atlwin.h>
#include <atlstr.h>
#include <atlsimpcoll.h>
#include <atlcomcli.h>

using namespace ATL;

static LONG DcAtlConstructed;
static LONG DcAtlLocalConstructed;
static BOOL DcAtlConstructedBeforeDllMain;

class CDcAtlGlobal
{
public:
    LONG m_Magic;

    CDcAtlGlobal(LONG *Counter) : m_Magic(0x5A5A)
    {
        InterlockedIncrement(Counter);
    }

    ~CDcAtlGlobal()
    {
        OutputDebugStringA("dcatl: destructor of a static object\r\n");
    }
};

static CDcAtlGlobal DcAtlGlobal1(&DcAtlConstructed);
static CDcAtlGlobal DcAtlGlobal2(&DcAtlConstructed);

static
CDcAtlGlobal &
DcAtlLocalStatic()
{
    static CDcAtlGlobal Local(&DcAtlLocalConstructed);

    return Local;
}

class CDcShape
{
public:
    virtual ~CDcShape() { }
    virtual int Sides() const = 0;
};

class CDcTriangle : public CDcShape
{
public:
    int Sides() const { return 3; }
};

class CDcSquare : public CDcShape
{
public:
    int Sides() const { return 4; }
};

class CDcUnknown : public IUnknown
{
    LONG m_Refs;

public:
    CDcUnknown() : m_Refs(1) { }
    virtual ~CDcUnknown() { }

    STDMETHODIMP QueryInterface(REFIID Iid, void **Object)
    {
        if (IsEqualIID(Iid, IID_IUnknown))
        {
            *Object = static_cast<IUnknown *>(this);
            AddRef();
            return S_OK;
        }
        *Object = NULL;
        return E_NOINTERFACE;
    }

    STDMETHODIMP_(ULONG) AddRef()
    {
        return InterlockedIncrement(&m_Refs);
    }

    STDMETHODIMP_(ULONG) Release()
    {
        LONG Refs = InterlockedDecrement(&m_Refs);

        if (!Refs)
            delete this;
        return Refs;
    }

    LONG Refs() const { return m_Refs; }
};

#define DC_ATL_LINES 5

class CDcAtlWindow : public CWindowImpl<CDcAtlWindow>
{
public:
    CStringW m_Lines[DC_ATL_LINES];
    LONG m_Clicks;

    CDcAtlWindow() : m_Clicks(0) { }

    DECLARE_WND_CLASS_EX(L"DcAtlWindow", CS_HREDRAW | CS_VREDRAW, COLOR_INFOBK)

    BEGIN_MSG_MAP(CDcAtlWindow)
        MESSAGE_HANDLER(WM_PAINT, OnPaint)
        MESSAGE_HANDLER(WM_LBUTTONDOWN, OnClick)
    END_MSG_MAP()

    LRESULT OnPaint(UINT, WPARAM, LPARAM, BOOL &)
    {
        PAINTSTRUCT Paint;
        TEXTMETRICW Metrics;
        HGDIOBJ OldFont;
        HDC Dc;
        int i;

        Dc = BeginPaint(&Paint);
        OldFont = SelectObject(Dc, GetStockObject(DEFAULT_GUI_FONT));
        GetTextMetricsW(Dc, &Metrics);
        SetBkMode(Dc, TRANSPARENT);
        SetTextColor(Dc, GetSysColor(COLOR_INFOTEXT));
        for (i = 0; i < DC_ATL_LINES; i++)
        {
            TextOutW(Dc, 4, 2 + i * Metrics.tmHeight, m_Lines[i], m_Lines[i].GetLength());
        }
        SelectObject(Dc, OldFont);
        EndPaint(&Paint);
        return 0;
    }

    LRESULT OnClick(UINT, WPARAM, LPARAM, BOOL &)
    {
        m_Clicks++;
        m_Lines[DC_ATL_LINES - 1].Format(L"Message map: %ld click(s)", m_Clicks);
        OutputDebugStringW(L"dcatl: " + m_Lines[DC_ATL_LINES - 1] + L"\r\n");
        Invalidate();
        return 0;
    }
};

extern "C"
BOOL
WINAPI
DllMain(
    HINSTANCE Instance,
    DWORD Reason,
    LPVOID Reserved)
{
    if (Reason == DLL_PROCESS_ATTACH)
    {
        DcAtlConstructedBeforeDllMain = (DcAtlConstructed == 2) &&
                                        (DcAtlGlobal1.m_Magic == 0x5A5A) &&
                                        (DcAtlGlobal2.m_Magic == 0x5A5A);
        DisableThreadLibraryCalls(Instance);
    }
    return TRUE;
}

extern "C"
BOOL
WINAPI
DcAtlTest(
    HWND Parent,
    LONG Left,
    LONG Top,
    LONG Right,
    LONG Bottom)
{
    CSimpleArray<CDcShape *> Shapes;
    CDcAtlWindow *Window;
    CDcUnknown *Object;
    LONG RefsHeld, RefsAfter;
    RECT Rect = { Left, Top, Right, Bottom };
    CStringA Report;
    int Sides = 0, Count, i;
    HWND Handle;

    /* Virtual calls, new and delete through the base class */
    Shapes.Add(new CDcTriangle);
    Shapes.Add(new CDcSquare);
    Shapes.Add(new CDcSquare);
    Count = Shapes.GetSize();
    for (i = 0; i < Count; i++)
    {
        Sides += Shapes[i]->Sides();
        delete Shapes[i];
    }

    /* A local static object is constructed once */
    DcAtlLocalStatic();
    DcAtlLocalStatic();

    /* CComPtr: copies, QueryInterface, release at the end of the scope */
    Object = new CDcUnknown;
    {
        CComPtr<IUnknown> First(Object);
        CComPtr<IUnknown> Second = First;
        CComPtr<IUnknown> Queried;

        First->QueryInterface(IID_IUnknown, reinterpret_cast<void **>(&Queried));
        RefsHeld = Object->Refs();
    }
    RefsAfter = Object->Refs();
    Object->Release();

    Window = new CDcAtlWindow;
    Window->m_Lines[0] = L"ATL CWindowImpl, through the SH-4 thunk";
    Window->m_Lines[1].Format(L"Global constructors: %ld of 2 %s; local static: %ld",
                              DcAtlConstructed,
                              DcAtlConstructedBeforeDllMain ? L"before DllMain" : L"LATE",
                              DcAtlLocalConstructed);
    Window->m_Lines[2].Format(L"Virtual calls: %d sides in %d shapes (expected 11)",
                              Sides, Count);
    Window->m_Lines[3].Format(L"CComPtr: %ld references held, %ld after (expected 4, 1)",
                              RefsHeld, RefsAfter);
    Window->m_Lines[4] = L"Message map: click here";

    Handle = Window->Create(Parent, Rect, NULL, WS_CHILD | WS_VISIBLE | WS_BORDER);

    Report.Format("dcatl: constructors %ld (before DllMain %d), local static %ld, "
                  "sides %d of %d shapes, CComPtr %ld/%ld, window %p\r\n",
                  DcAtlConstructed, DcAtlConstructedBeforeDllMain,
                  DcAtlLocalConstructed, Sides, Count, RefsHeld, RefsAfter, Handle);
    OutputDebugStringA(Report);
    if (!Handle)
    {
        delete Window;
        return FALSE;
    }
    return TRUE;
}
