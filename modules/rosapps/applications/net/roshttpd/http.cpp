/*
 * COPYRIGHT:   See COPYING in the top level directory
 * PROJECT:     ReactOS HTTP Daemon
 * FILE:        http.cpp
 * PURPOSE:     HTTP 1.1 parser engine
 * PROGRAMMERS: Casper S. Hornstrup (chorns@users.sourceforge.net)
 * REVISIONS:
 *   CSH  01/09/2000 Created
 *   2026 (SH-4 port): the request is complete at the empty line after its
 *        header fields, whatever they are (a field missing from the old
 *        tables, as browsers send now, left the request waiting forever,
 *        and empty lines before it looped); only the request line is used
 */
#include <debug.h>
#include <string.h>
#include <http.h>

static const CHAR MethodTable[NUMMETHODS][8] = {"OPTIONS", "GET", "HEAD", "POST", "PUT",
    "DELETE", "TRACE"};

// Default constructor
CHttpParser::CHttpParser()
{
    nHead = 0;
    nMethodNo = 0;
    bUnknownMethod = FALSE;
    bBadRequest = FALSE;
    sUri[0] = 0;
    sVersion[0] = 0;
    sMethod[0] = 0;
}

// Default destructor
CHttpParser::~CHttpParser()
{
}

// Returns TRUE when the buffer is full without a whole request
BOOL CHttpParser::Full()
{
    return (nHead >= sizeof(sBuffer) - 1);
}

// Returns TRUE if a complete HTTP request is in buffer (then parsed:
// bUnknownMethod, bBadRequest)
BOOL CHttpParser::Complete()
{
    LPSTR lpsStart = sBuffer;

    sBuffer[nHead] = 0;

    // RFC 2068: empty lines before a request line are ignored
    while ((*lpsStart == 13) || (*lpsStart == 10))
        lpsStart++;

    // The header fields end with an empty line
    if ((strstr(lpsStart, "\r\n\r\n") == NULL) && (strstr(lpsStart, "\n\n") == NULL))
        return FALSE;

    if (lpsStart != sBuffer)
        memmove(sBuffer, lpsStart, strlen(lpsStart) + 1);
    if (!Parse())
        bBadRequest = TRUE;
    return TRUE;
}

// Request-Line = Method SP Request-URI SP HTTP-Version CRLF
BOOL CHttpParser::Parse()
{
    LPSTR lpsEnd, lpsUri, lpsVersion;
    UINT i, nLength;

    bUnknownMethod = FALSE;
    bBadRequest = FALSE;

    lpsEnd = strpbrk(sBuffer, "\r\n");
    if (lpsEnd == NULL)
        return FALSE;
    *lpsEnd = 0;

    // Method
    lpsUri = strchr(sBuffer, ' ');
    if (lpsUri == NULL)
        return FALSE;
    nLength = lpsUri - sBuffer;
    if (nLength >= sizeof(sMethod))
        return FALSE;
    memcpy(sMethod, sBuffer, nLength);
    sMethod[nLength] = 0;
    lpsUri++;

    // URI and version
    lpsVersion = strchr(lpsUri, ' ');
    if (lpsVersion == NULL)
        return FALSE;
    nLength = lpsVersion - lpsUri;
    if ((nLength == 0) || (nLength >= sizeof(sUri)))
        return FALSE;
    memcpy(sUri, lpsUri, nLength);
    sUri[nLength] = 0;
    lpsVersion++;
    if (strlen(lpsVersion) >= sizeof(sVersion))
        return FALSE;
    strcpy(sVersion, lpsVersion);

    for (i = 0; i < NUMMETHODS; i++) {
        if (strcmp(MethodTable[i], sMethod) == 0) {
            nMethodNo = i;
            return TRUE;
        }
    }
    bUnknownMethod = TRUE;
    return TRUE;
}
