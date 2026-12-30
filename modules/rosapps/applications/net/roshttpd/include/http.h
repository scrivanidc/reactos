/*
 * COPYRIGHT:   See COPYING in the top level directory
 * PROJECT:     ReactOS HTTP Daemon
 * FILE:        include/http.h
 */
#ifndef __HTTP_H
#define __HTTP_H

#include <windows.h>

// Generel HTTP related constants
#define NUMMETHODS 7

// HTTP method constants
#define hmOPTIONS	0
#define hmGET		1
#define hmHEAD		2
#define hmPOST		3
#define hmPUT		4
#define hmDELETE	5
#define hmTRACE		6

// The request: its line (method, URI, version); the header fields are
// read up to the empty line that ends them, and not used
class CHttpParser {
public:
    CHAR sBuffer[4096];
    UINT nHead;                 // Bytes received
    CHAR sUri[1024];
    CHAR sVersion[16];
    CHAR sMethod[16];
    UINT nMethodNo;
    BOOL bUnknownMethod;
    BOOL bBadRequest;
    CHttpParser();
    ~CHttpParser();
    BOOL Complete();
    BOOL Full();
private:
    BOOL Parse();
};

#endif /* __HTTP_H */
