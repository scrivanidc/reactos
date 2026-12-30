/*
 * COPYRIGHT:   See COPYING in the top level directory
 * PROJECT:     ReactOS HTTP Daemon
 * FILE:        httpd.cpp
 * PURPOSE:     HTTP daemon
 * PROGRAMMERS: Casper S. Hornstrup (chorns@users.sourceforge.net)
 * REVISIONS:
 *   CSH  01/09/2000 Created
 *   2026 (SH-4 port): the type of a file by its extension (all were
 *        text/plain), GET and HEAD, "%XX" in the paths, no ".." (any
 *        file of the disk could be read), index.html of folders, one
 *        request per connection (closed after the answer, or when idle),
 *        the connection threads end and are freed, a line per request
 */
#include <debug.h>
#include <new>
#include <malloc.h>
#include <stdio.h>
#include <string.h>
#include <config.h>
#include <httpd.h>
#include <error.h>

using namespace std;

static const CHAR HttpMsg400[] = "<HTML><HEAD><TITLE>400 Bad Request</TITLE></HEAD>\r\n<BODY><H1>400 Bad Request</H1>\r\nThe request had bad syntax.<BR>\r\n</BODY></HTML>\r\n";
static const CHAR HttpMsg403[] = "<HTML><HEAD><TITLE>403 Forbidden</TITLE></HEAD>\r\n<BODY><H1>403 Forbidden</H1>\r\nThe requested URL is outside of the server's folder.<BR>\r\n</BODY></HTML>\r\n";
static const CHAR HttpMsg404[] = "<HTML><HEAD><TITLE>404 Not Found</TITLE></HEAD>\r\n<BODY><H1>404 Not Found</H1>\r\nThe requested URL was not found on this server.<BR>\r\n</BODY></HTML>\r\n";
static const CHAR HttpMsg500[] = "<HTML><HEAD><TITLE>500 Internal Server Error</TITLE></HEAD>\r\n<BODY><H1>500 Internal Server Error</H1>\r\nAn internal error occurred.<BR>\r\n</BODY></HTML>\r\n";
static const CHAR HttpMsg501[] = "<HTML><HEAD><TITLE>501 Not Implemented</TITLE></HEAD>\r\n<BODY><H1>501 Not Implemented</H1>\r\nThe method is not implemented: this server only sends files (GET, HEAD).<BR>\r\n</BODY></HTML>\r\n";

// The content types, by extension
static const struct {
    LPCSTR Extension;
    LPCSTR Type;
} MimeTable[] = {
    { "html", "text/html" },  { "htm", "text/html" },   { "txt", "text/plain" },
    { "css", "text/css" },    { "js", "application/javascript" },
    { "json", "application/json" }, { "xml", "text/xml" },
    { "png", "image/png" },   { "gif", "image/gif" },   { "jpg", "image/jpeg" },
    { "jpeg", "image/jpeg" }, { "bmp", "image/bmp" },   { "ico", "image/x-icon" },
    { "svg", "image/svg+xml" }, { "wav", "audio/wav" }, { "mp3", "audio/mpeg" },
    { "pdf", "application/pdf" }, { "zip", "application/zip" },
    { "7z", "application/x-7z-compressed" },
};

static LPCSTR GetContentType(LPCSTR lpsFilename)
{
    LPCSTR lpsDot = strrchr(lpsFilename, '.');
    LPCSTR lpsSlash = strrchr(lpsFilename, '\\');
    UINT i;

    if ((lpsDot != NULL) && ((lpsSlash == NULL) || (lpsDot > lpsSlash))) {
        for (i = 0; i < sizeof(MimeTable) / sizeof(MimeTable[0]); i++) {
            if (_stricmp(lpsDot + 1, MimeTable[i].Extension) == 0)
                return MimeTable[i].Type;
        }
    }
    return "application/octet-stream";
}

static INT HexValue(CHAR c)
{
    if ((c >= '0') && (c <= '9'))
        return c - '0';
    if ((c >= 'a') && (c <= 'f'))
        return c - 'a' + 10;
    if ((c >= 'A') && (c <= 'F'))
        return c - 'A' + 10;
    return -1;
}


// *************************** CHttpClient ***************************

// Default constructor
CHttpClient::CHttpClient()
{
    bStop = FALSE;
    bDone = FALSE;
}

// Constructor with server socket as starter value
CHttpClient::CHttpClient(CServerSocket *serversocket)
{
	ServerSocket = serversocket;
    bStop = FALSE;
    bDone = FALSE;
}

// TRUE once the request was answered or the client went away
BOOL CHttpClient::Done()
{
    return bDone;
}

// A line for the console: client, request, answer
void CHttpClient::Log(LPCSTR lpsStatus)
{
    printf("%s  %s %s  %s\n", inet_ntoa(SockAddrIn.sin_addr),
           Parser.sMethod[0] ? Parser.sMethod : "-",
           Parser.sUri[0] ? Parser.sUri : "-", lpsStatus);
}

// The resource of the request URI (|http://host|/path/file|?query|), as a
// path below the server's folder ("\" for "/", "%XX" decoded); FALSE if it
// would leave the folder
BOOL CHttpClient::GetResource(LPSTR lpsResource, UINT nLength)
{
    LPCSTR lpsStr = Parser.sUri;
    LPCSTR lpsPos;
    UINT i = 0;
    INT nHigh, nLow;
    CHAR c;

    // An absolute URI: from the path on
    lpsPos = strstr(lpsStr, "://");
    if (lpsPos != NULL) {
        lpsStr = strchr(lpsPos + 3, '/');
        if (lpsStr == NULL)
            lpsStr = "/";
    }

    while (*lpsStr == '/')
        lpsStr++;

    for (; *lpsStr && (*lpsStr != '?') && (*lpsStr != '#'); lpsStr++) {
        c = *lpsStr;
        if ((c == '%') && ((nHigh = HexValue(lpsStr[1])) >= 0) &&
            ((nLow = HexValue(lpsStr[2])) >= 0)) {
            c = (CHAR)((nHigh << 4) | nLow);
            lpsStr += 2;
        } else if (c == '+') {
            c = ' ';
        }
        if (c == '/')
            c = '\\';
        // No drive, no stream, no control character
        if ((c == ':') || ((UCHAR)c < ' '))
            return FALSE;
        if (i + 1 >= nLength)
            return FALSE;
        lpsResource[i++] = c;
    }
    lpsResource[i] = 0;

    // No ".." as a part of the path
    for (lpsPos = lpsResource; (lpsPos = strstr(lpsPos, "..")) != NULL; lpsPos += 2) {
        if (((lpsPos == lpsResource) || (lpsPos[-1] == '\\')) &&
            ((lpsPos[2] == 0) || (lpsPos[2] == '\\')))
            return FALSE;
    }
    return TRUE;
}

// Process HTTP request
VOID CHttpClient::ProcessRequest()
{
    CHAR sResource[MAX_PATH];
    CHAR sPath[MAX_PATH + 32];
    CHAR sLocation[sizeof(Parser.sUri) + 2];
    DWORD dwAttributes;
    UINT nLength;

    if (Parser.bBadRequest) {
        Report("400 Bad Request", HttpMsg400);
        return;
    }
    if (Parser.bUnknownMethod ||
        ((Parser.nMethodNo != hmGET) && (Parser.nMethodNo != hmHEAD))) {
        Report("501 Not Implemented", HttpMsg501);
        return;
    }

    if (!GetResource(sResource, sizeof(sResource))) {
        Report("403 Forbidden", HttpMsg403);
        return;
    }

    if (strlen(pConfiguration->GetHttpBase()) + strlen(sResource) + 16 >= sizeof(sPath)) {
        Report("404 Not Found", HttpMsg404);
        return;
    }
    strcpy(sPath, pConfiguration->GetHttpBase());
    strcat(sPath, sResource);

    // A folder: its default page; asked for without its "/", the browser
    // is sent to it with the "/" (or its relative links would be wrong)
    nLength = strlen(sPath);
    dwAttributes = GetFileAttributesA(sPath);
    if ((dwAttributes != INVALID_FILE_ATTRIBUTES) && (dwAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        if ((sResource[0] != 0) && (sPath[nLength - 1] != '\\')) {
            LPSTR lpsQuery;

            strcpy(sLocation, Parser.sUri);
            lpsQuery = strpbrk(sLocation, "?#");
            if (lpsQuery != NULL)
                *lpsQuery = 0;
            strcat(sLocation, "/");
            Redirect(sLocation);
            return;
        }
        if (sPath[nLength - 1] != '\\')
            strcat(sPath, "\\");
        CIterator<LPSTR> *i = pConfiguration->GetDefaultResources()->CreateIterator();
        i->First();
        if (!i->IsDone())
            strcat(sPath, i->CurrentItem());
        delete i;
    }

    SendFile(sPath, Parser.nMethodNo == hmHEAD);
}

// Send a file to socket
VOID CHttpClient::SendFile(LPCSTR lpsFilename, BOOL bHeadOnly)
{
    CHAR str[255];
    union BigNum {
      unsigned long long Big;
        struct {
            DWORD Low;
            DWORD High;
        } u;
    } nTotalBytes;
	DWORD nBytesToRead;
	DWORD nBytesRead;
	BOOL bStatus;

	// Try to open file
    hFile = CreateFileA(lpsFilename,
        GENERIC_READ,               // Open for reading
        FILE_SHARE_READ,            // Share for reading
        NULL,                       // No security
        OPEN_EXISTING,              // Existing file only
        FILE_ATTRIBUTE_NORMAL,      // Normal file
        NULL);                      // No attr. template
    if (hFile == INVALID_HANDLE_VALUE) {
        // File not found
        Report("404 Not Found", HttpMsg404);
        return;
    }
    // Get file size
    nTotalBytes.u.Low = GetFileSize(hFile, &nTotalBytes.u.High);
    if ((nTotalBytes.u.Low == 0xFFFFFFFF) && ((GetLastError()) != NO_ERROR)) {
        // Internal server error
		Report("500 Internal Server Error", HttpMsg500);
		// Close file
		CloseHandle(hFile);
        return;
    }

	nBufferSize = HTTPD_FILE_BUFFER;
	lpsBuffer = (PCHAR) malloc(nBufferSize);
	if (lpsBuffer == NULL) {
		// Internal server error
		Report("500 Internal Server Error", HttpMsg500);
		// Close file
		CloseHandle(hFile);
		return;
	}

    SendText("HTTP/1.1 200 OK");
    SendText("Server: ROSHTTPD");
    SendText("MIME-version: 1.0");
    sprintf(str, "Content-Type: %s", GetContentType(lpsFilename));
    SendText(str);
    sprintf(str, "Content-Length: %lu", nTotalBytes.u.Low);
    SendText(str);
    SendText("Connection: close");
    SendText("");

	// Read and transmit file
	nTotalRead = 0;
	nFileSize = bHeadOnly ? 0 : nTotalBytes.Big;
	bStop = FALSE;
	bStatus = TRUE;
	while ((!bStop) && (bStatus) && (nTotalRead < nFileSize)) {
		if (nTotalRead + nBufferSize < nFileSize)
			nBytesToRead = nBufferSize;
		else nBytesToRead = nFileSize - nTotalRead;

		bStatus = ReadFile(hFile, lpsBuffer, nBytesToRead, &nBytesRead, NULL) && (nBytesRead != 0);
		if (bStatus) {
			bStatus = (Transmit(lpsBuffer, nBytesRead) == (INT)nBytesRead);
			nTotalRead += nBytesRead;
		}
    }

	// We can't send an error message here as we are in the process of
	// sending a file: the connection ends early instead
	Log(bStatus ? "200 OK" : "200 OK (interrupted)");

	// Free allocated memory
	free(lpsBuffer);

	// Close file
    CloseHandle(hFile);
}

// Report something to client
VOID CHttpClient::Report(LPCSTR lpsCode, LPCSTR lpsStr)
{
    CHAR sTmp[128];

    sprintf(sTmp, "HTTP/1.1 %s", lpsCode);
    SendText(sTmp);
    SendText("Server: ROSHTTPD");
    SendText("MIME-version: 1.0");
    SendText("Content-Type: text/html");
    sprintf(sTmp, "Content-Length: %u", (lpsStr != NULL) ? (UINT)strlen(lpsStr) : 0);
    SendText(sTmp);
    SendText("Connection: close");
    SendText("");
    if ((lpsStr != NULL) && (Parser.nMethodNo != hmHEAD))
        Transmit(lpsStr, strlen(lpsStr));
    Log(lpsCode);
}

// Send the browser to another URL (a folder with its "/")
VOID CHttpClient::Redirect(LPCSTR lpsLocation)
{
    CHAR sTmp[sizeof(Parser.sUri) + 16];

    SendText("HTTP/1.1 301 Moved Permanently");
    SendText("Server: ROSHTTPD");
    sprintf(sTmp, "Location: %s", lpsLocation);
    SendText(sTmp);
    SendText("Content-Length: 0");
    SendText("Connection: close");
    SendText("");
    Log("301 Moved Permanently");
}

// OnRead event handler
VOID CHttpClient::OnRead()
{
	LONG nCount;

	if (bDone)
		return;

	nCount = Receive((LPSTR) &Parser.sBuffer[Parser.nHead],
        sizeof(Parser.sBuffer) - 1 - Parser.nHead);
	if (nCount <= 0)
		return;
    Parser.nHead += nCount;

    if (Parser.Complete()) {
		ProcessRequest();
		bDone = TRUE;
    } else if (Parser.Full()) {
		// A request line and fields longer than the buffer
		Report("400 Bad Request", HttpMsg400);
		bDone = TRUE;
	}
}

// OnClose event handler
VOID CHttpClient::OnClose()
{
	// Stop sending file if we are doing that now
	bStop = TRUE;
	bDone = TRUE;
}


// ************************ CHttpClientThread ************************

// Constructor with client socket as starter value
CHttpClientThread::CHttpClientThread(LPCServerClientSocket lpSocket)
    : CServerClientThread(lpSocket)
{
}

// Execute client thread code: the connection, until it is answered, the
// client goes away or it stays idle too long
VOID CHttpClientThread::Execute()
{
    CHttpClient *Client = (CHttpClient *) ClientSocket;
    DWORD dwStart = GetTickCount();

	while (!Terminated() && !Client->Done()) {
		Client->MessageLoop();
		if (GetTickCount() - dwStart > HTTPD_IDLE_MS)
			break;
    }

	// Closes the connection
	delete ClientSocket;
	ClientSocket = NULL;
}


// *************************** CHttpDaemon ***************************

// Default constructor
CHttpDaemon::CHttpDaemon()
{
    State = hsStopped;
	Start();
}

// Default destructor
CHttpDaemon::~CHttpDaemon()
{
	if (State==hsRunning)
		Stop();
}

// Return daemon state
HTTPdState CHttpDaemon::GetState() const
{
	return State;
}

// Start HTTP daemon
BOOL CHttpDaemon::Start()
{
	assert(State==hsStopped);

	SetPort(pConfiguration->GetPort());

	Open();

	State = hsRunning;

    return TRUE;
}

// Stop HTTP daemon
BOOL CHttpDaemon::Stop()
{
	assert(State==hsRunning);

	Close();

	State = hsStopped;

    return TRUE;
}

// OnGetSocket event handler
LPCServerClientSocket CHttpDaemon::OnGetSocket(LPCServerSocket lpServerSocket)
{
	return new CHttpClient(lpServerSocket);
}

// OnGetThread event handler
LPCServerClientThread CHttpDaemon::OnGetThread(LPCServerClientSocket lpSocket)
{
	return new CHttpClientThread(lpSocket);
}

// OnAccept event handler
VOID CHttpDaemon::OnAccept(LPCServerClientThread lpThread)
{
}


// ************************ CHttpDaemonThread ************************

// Execute daemon thread code: the listening socket, until the program
// ends (each turn waits for a connection a little)
VOID CHttpDaemonThread::Execute()
{
	try {
		Daemon = NULL;
		Daemon = new CHttpDaemon;

		while (!Terminated())
			Daemon->MessageLoop();
		delete Daemon;
	} catch (ESocket e) {
		ReportErrorStr(e.what());
	} catch	(bad_alloc&) {
		ReportErrorStr(TS("Insufficient resources."));
	}
}
