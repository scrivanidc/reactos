/*
 * COPYRIGHT:   See COPYING in the top level directory
 * PROJECT:     ReactOS HTTP Daemon
 * FILE:        roshttpd.cpp
 * PURPOSE:     Main program
 * PROGRAMMERS: Casper S. Hornstrup (chorns@users.sourceforge.net)
 * REVISIONS:
 *   CSH  01/09/2000 Created
 *   2026 (SH-4 port): the port and the folder on the command line (the
 *        folder by default: roshttpd in the Windows folder), the
 *        addresses to browse to, Ctrl+C stops the daemon; the main thread
 *        waits for it (it polled at 100% of the processor)
 */
#include <debug.h>
#include <new>
#include <winsock2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <config.h>
#include <error.h>
#include <httpd.h>

using namespace std;

static volatile BOOL bStopRequested = FALSE;

// Ctrl+C, Ctrl+Break, the console closed: the daemon stops
static BOOL WINAPI ConsoleHandler(DWORD dwCtrlType)
{
    bStopRequested = TRUE;
    if (pDaemonThread != NULL)
        pDaemonThread->Terminate();
    return TRUE;
}

// The addresses of this computer, as URLs
static VOID PrintAddresses(USHORT wPort)
{
    CHAR sHost[256];
    CHAR sPort[16] = "";
    struct hostent *lpHost;
    INT i;

    if (wPort != 80)
        sprintf(sPort, ":%u", wPort);
    if ((gethostname(sHost, sizeof(sHost)) == 0) &&
        ((lpHost = gethostbyname(sHost)) != NULL) && (lpHost->h_addrtype == AF_INET)) {
        for (i = 0; lpHost->h_addr_list[i] != NULL; i++) {
            printf("  http://%s%s/\n",
                   inet_ntoa(*(struct in_addr *)lpHost->h_addr_list[i]), sPort);
        }
    }
    printf("  http://localhost%s/\n", sPort);
}

static VOID Usage()
{
    printf("Usage: roshttpd [port] [folder]\n"
           "  port    the TCP port to listen on (80 by default)\n"
           "  folder  the folder whose files are served (by default\n"
           "          roshttpd in the Windows folder: %%SystemRoot%%\\roshttpd)\n");
}

VOID Run(USHORT wPort, LPCSTR lpsFolder)
{
    CHAR sFolder[MAX_PATH];
    DWORD dwAttributes;
    UINT nLength;

    try {
        InitWinsock();
    } catch (ESocket& e) {
        ReportErrorStr(e.what());
        return;
    }

    pDaemonThread = NULL;
	pConfiguration = NULL;

	try {
        // Create configuration object
		pConfiguration = new CConfig;
        pConfiguration->Default();
        pConfiguration->SetPort(wPort);

        // The folder, with its final "\"
        if (lpsFolder != NULL) {
            GetFullPathNameA(lpsFolder, sizeof(sFolder) - 1, sFolder, NULL);
        } else {
            nLength = GetEnvironmentVariableA("SystemRoot", sFolder, sizeof(sFolder) - 16);
            if ((nLength == 0) || (nLength >= sizeof(sFolder) - 16))
                strcpy(sFolder, "C:\\ReactOS");
            strcat(sFolder, "\\roshttpd");
        }
        nLength = strlen(sFolder);
        if ((nLength != 0) && (sFolder[nLength - 1] != '\\'))
            strcat(sFolder, "\\");
        free(pConfiguration->GetHttpBase());
        pConfiguration->SetHttpBase(_strdup(sFolder));

        dwAttributes = GetFileAttributesA(sFolder);
        if ((dwAttributes == INVALID_FILE_ATTRIBUTES) ||
            !(dwAttributes & FILE_ATTRIBUTE_DIRECTORY))
            printf("Warning: the folder %s does not exist: every page will be 404.\n", sFolder);

        printf("Serving %s on port %u:\n", sFolder, wPort);
        PrintAddresses(wPort);

        SetConsoleCtrlHandler(ConsoleHandler, TRUE);

        // Create daemon object
        pDaemonThread = new CHttpDaemonThread;
        pDaemonThread->Start();

        // Until Ctrl+C, or the daemon could not start
        while (!pDaemonThread->Finished())
            Sleep(250);

		delete pDaemonThread;
		pDaemonThread = NULL;

		if (pConfiguration != NULL)
		    delete pConfiguration;
	} catch (bad_alloc&) {
		if (pConfiguration != NULL)
			delete pConfiguration;
		ReportErrorStr(TS("Insufficient resources."));
	}

    try {
        DeinitWinsock();
    } catch (ESocket& e) {
    }
}

/* Program entry point */
int main(int argc, char* argv[])
{
    LPCSTR lpsFolder = NULL;
    USHORT wPort = dcfgDefaultPort;
    LONG nPort;
    LPSTR lpsEnd;
    INT i;

    printf("ReactOS HTTP Daemon\n");

    for (i = 1; i < argc; i++) {
        if ((strcmp(argv[i], "/?") == 0) || (strcmp(argv[i], "-h") == 0) ||
            (strcmp(argv[i], "--help") == 0)) {
            Usage();
            return 0;
        }
        nPort = strtol(argv[i], &lpsEnd, 10);
        if ((*lpsEnd == 0) && (lpsEnd != argv[i])) {
            if ((nPort < 1) || (nPort > 65535)) {
                printf("The port must be 1 to 65535.\n");
                return 1;
            }
            wPort = (USHORT)nPort;
        } else {
            lpsFolder = argv[i];
        }
    }

    printf("Type Control-C to stop.\n");

    Run(wPort, lpsFolder);

    printf("Daemon stopped.\n");
    return 0;
}
