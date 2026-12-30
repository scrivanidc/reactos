/*
 * COPYRIGHT:   See COPYING in the top level directory
 * PROJECT:     ReactOS HTTP Daemon
 * FILE:        socket.cpp
 * PURPOSE:     Socket classes
 * PROGRAMMERS: Casper S. Hornstrup (chorns@users.sourceforge.net)
 * REVISIONS:
 *   CSH  01/09/2000 Created
 *   2026 (SH-4 port): the message loops wait for their events (they
 *        polled at 100% of the processor), whole buffers are sent on the
 *        non-blocking sockets, connections that ended are freed
 */
#include <socket.h>
#include <string.h>
#include <error.h>
#include <iterator.h>

// ***************************** CSocket *****************************

// Default constructor
CSocket::CSocket()
{
    Active = FALSE;
	Event  = WSA_INVALID_EVENT;
	Events = 0;
	Socket = INVALID_SOCKET;

	// INET address family
	SockAddrIn.sin_family = AF_INET;

    // Any address will do
    SockAddrIn.sin_addr.s_addr = INADDR_ANY;

    // Convert to network ordering
    SockAddrIn.sin_port = htons(0);
}

// Default destructor
CSocket::~CSocket()
{
}

// Return winsock socket handle
SOCKET CSocket::GetSocket()
{
	return Socket;
}

// Set winsock socket handle
VOID CSocket::SetSocket(SOCKET socket)
{
	Socket = socket;
}


// Return socket address
SOCKADDR_IN CSocket::GetSockAddrIn()
{
	return SockAddrIn;
}

// Set socket address
VOID CSocket::SetSockAddrIn(SOCKADDR_IN sockaddrin)
{
	SockAddrIn = sockaddrin;
}

// Associate winsock events with socket
VOID CSocket::SetEvents(LONG lEvents)
{
	if (Event == WSA_INVALID_EVENT) {
		// Create socket event
		Event = WSACreateEvent();
		if (Event == WSA_INVALID_EVENT)
			throw ESocketOpen(TS("Unable to create event."));
	}

	if (lEvents != Events) {
		// Associate network events with socket
		if (WSAEventSelect(Socket, Event, lEvents) == SOCKET_ERROR)
			throw ESocketOpen(TS("Unable to select socket events."));
		Events = lEvents;
	}
}

// Return associated winsock events
LONG CSocket::GetEvents()
{
	return Events;
}

// Open socket
VOID CSocket::Open()
{
}

// Close socket
VOID CSocket::Close()
{
}


// *********************** CServerClientSocket ***********************

// Constructor with serversocket as parameter
CServerClientSocket::CServerClientSocket(LPCServerSocket lpServerSocket)
{
    ServerSocket = lpServerSocket;
}

// Destructor: the connection ends with its object
CServerClientSocket::~CServerClientSocket()
{
	Disconnect();
}

// Close the connection and its event
VOID CServerClientSocket::Disconnect()
{
	if (Socket != INVALID_SOCKET) {
		if (Event != WSA_INVALID_EVENT)
			WSAEventSelect(Socket, Event, 0);
		shutdown(Socket, SD_BOTH);
		closesocket(Socket);
		Socket = INVALID_SOCKET;
	}
	if (Event != WSA_INVALID_EVENT) {
		WSACloseEvent(Event);
		Event = WSA_INVALID_EVENT;
	}
}

// Transmit data to socket. The socket is non-blocking (WSAEventSelect):
// a full send buffer is waited for, so that the whole buffer goes out
INT CServerClientSocket::Transmit( LPCSTR lpsBuffer, UINT nLength)
{
    UINT nSent = 0;
    INT nCount;
    fd_set wfds;
    struct timeval tv;

    while (nSent < nLength) {
        nCount = send(Socket, &lpsBuffer[nSent], nLength - nSent, 0);
        if (nCount == SOCKET_ERROR) {
            if (WSAGetLastError() != WSAEWOULDBLOCK)
                return SOCKET_ERROR;
            FD_ZERO(&wfds);
            FD_SET(Socket, &wfds);
            tv.tv_sec = SOCKET_SEND_SECONDS;
            tv.tv_usec = 0;
            if (select(0, NULL, &wfds, NULL, &tv) <= 0)
                return SOCKET_ERROR;
            continue;
        }
        nSent += nCount;
    }
    return (INT)nSent;
}

// Send a string to socket
INT CServerClientSocket::SendText( LPCSTR lpsText)
{
    static CHAR crlf[3] = {0x0D, 0x0A, 0x00};
    INT nCount;

    nCount = Transmit(lpsText, strlen(lpsText));
    nCount += Transmit(crlf, strlen(crlf));
    return nCount;
}

// Receive data from socket
INT CServerClientSocket::Receive(LPSTR lpsBuffer, UINT nLength)
{
    return recv(Socket, lpsBuffer, nLength, 0);
}

// Wait a little for winsock events and process them
VOID CServerClientSocket::MessageLoop()
{
    DWORD nStatus;
    WSANETWORKEVENTS NetworkEvents;

    if (Event == WSA_INVALID_EVENT) {
        Sleep(SOCKET_WAIT_MS);
        return;
    }
    nStatus = WSAWaitForMultipleEvents(1, &Event, FALSE, SOCKET_WAIT_MS, FALSE);
    if ((nStatus == WSA_WAIT_EVENT_0) && (WSAEnumNetworkEvents(Socket, Event, &NetworkEvents) != SOCKET_ERROR)) {
        if ((NetworkEvents.lNetworkEvents & FD_READ) != 0) {
			OnRead();
		}
        if ((NetworkEvents.lNetworkEvents & FD_CLOSE) != 0) {
			OnClose();
        }
    }
}

// Return server socket that own this socket
LPCServerSocket CServerClientSocket::GetServerSocket()
{
	return ServerSocket;
}


// *********************** CServerClientThread ***********************

CServerClientThread::CServerClientThread(LPCServerClientSocket lpSocket)
{
	ClientSocket = lpSocket;
	Owner = lpSocket->GetServerSocket();
}

CServerClientThread::~CServerClientThread()
{
	// The client socket may be gone already (the thread frees it)
	if (Owner != NULL)
		Owner->RemoveClient((LPCServerClientThread) this);
}


// ************************** CServerSocket **************************

// Default constructor
CServerSocket::CServerSocket()
{
}

// Default destructor
CServerSocket::~CServerSocket()
{
	if (Active)
		Close();
}

// Open server socket so clients can connect
VOID CServerSocket::Open()
{
	assert(!Active);

	// Convert to network ordering
	SockAddrIn.sin_port = htons(Port);

	if (Socket == INVALID_SOCKET) {
		// Create socket
		Socket = socket(AF_INET, SOCK_STREAM, 0);
		if (Socket == INVALID_SOCKET)
	        throw ESocketOpen(TS("Unable to allocate a socket."));
	}

	// Associate an address with server socket
	if (bind(Socket, (struct sockaddr FAR *) &SockAddrIn, sizeof(SockAddrIn)) == SOCKET_ERROR)
		throw ESocketOpen(TS("Unable to associate address with socket (is the port in use?)."));

	// Listen for incoming connections
	if (listen(Socket, MAX_PENDING_CONNECTS) != 0)
		throw ESocketOpen(TS("Unable to listen on socket."));

	// Associate network events with socket
	SetEvents(FD_ACCEPT | FD_CONNECT | FD_CLOSE);

	Active = TRUE;
}

// Close server socket and all current connections
VOID CServerSocket::Close()
{
	CIterator<LPCServerClientThread> *i;
	LPCServerClientThread lpThread;

	assert(Active);

	if (Event != WSA_INVALID_EVENT) {
		// Tell winsock not to notify us about any events
		if (WSAEventSelect(Socket, Event, 0) == SOCKET_ERROR)
			throw ESocketClose(TS("Unable to select socket events."));

		if (!WSACloseEvent(Event))
			throw ESocketClose(TS("Unable to close socket event."));
		Event = WSA_INVALID_EVENT;
	}

	// Terminate and free all client threads (each one leaves the list as
	// it is freed)
	for (;;) {
		i = Connections.CreateIterator();
		i->First();
		lpThread = i->IsDone() ? NULL : i->CurrentItem();
		delete i;
		if (lpThread == NULL)
			break;
		lpThread->Terminate();
		delete lpThread;
	}

	closesocket(Socket);
	Socket = INVALID_SOCKET;

	Active = FALSE;
}

// Set port number to listen on
VOID CServerSocket::SetPort(UINT nPort)
{
	assert(!Active);

	Port = nPort;
}

// Free the connections whose thread has ended
VOID CServerSocket::ReapClients()
{
	CIterator<LPCServerClientThread> *i;
	LPCServerClientThread lpThread;

	for (;;) {
		lpThread = NULL;
		i = Connections.CreateIterator();
		for (i->First(); !i->IsDone(); i->Next()) {
			if (i->CurrentItem()->Finished()) {
				lpThread = i->CurrentItem();
				break;
			}
		}
		delete i;
		if (lpThread == NULL)
			break;
		delete lpThread;
	}
}

// Wait a little for winsock events and process them
VOID CServerSocket::MessageLoop()
{
    DWORD nStatus;
	INT nAddrLen;
	SOCKET ClientSocket;
	SOCKADDR_IN SockAddrIn;
    WSANETWORKEVENTS NetworkEvents;
	LPCServerClientSocket lpClient;
	LPCServerClientThread lpThread;

	ReapClients();

	if (Event == WSA_INVALID_EVENT) {
		Sleep(SOCKET_WAIT_MS);
		return;
	}
    nStatus = WSAWaitForMultipleEvents(1, &Event, FALSE, SOCKET_WAIT_MS, FALSE);
    if ((nStatus == WSA_WAIT_EVENT_0) && (WSAEnumNetworkEvents(Socket, Event, &NetworkEvents) != SOCKET_ERROR)) {
        if ((NetworkEvents.lNetworkEvents & FD_ACCEPT) != 0) {
			lpClient = OnGetSocket(this);
			nAddrLen = sizeof(SockAddrIn);
			ClientSocket = accept(Socket, (SOCKADDR *) &SockAddrIn, &nAddrLen);
			if (ClientSocket != INVALID_SOCKET) {
				// Set socket handle
				lpClient->SetSocket(ClientSocket);
				// Set socket address
				lpClient->SetSockAddrIn(SockAddrIn);
				// Set winsock events
				lpClient->SetEvents(FD_READ | FD_CLOSE);
				// Create client connection thread
				lpThread = OnGetThread(lpClient);
				// Add client thread to connection list
				InsertClient(lpThread);
				// Call OnAccept event handler
				OnAccept(lpThread);
				// Run it
				lpThread->Start();
			} else {
				// Nothing to accept after all (the client went away)
				delete lpClient;
				lpClient = NULL;
			}
		}
        /*if ((NetworkEvents.lNetworkEvents & FD_CONNECT) != 0) {
        }
        if ((NetworkEvents.lNetworkEvents & FD_CLOSE) != 0) {
        }*/
    }
}

// Insert client into connection list
VOID CServerSocket::InsertClient(LPCServerClientThread lpClient)
{
	Connections.Insert(lpClient);
}

// Remove client from connection list
VOID CServerSocket::RemoveClient(LPCServerClientThread lpClient)
{
	Connections.Remove(lpClient);
}

// OnGetSocket event handler
LPCServerClientSocket CServerSocket::OnGetSocket(LPCServerSocket lpServerSocket)
{
	return NULL;
}

// OnGetThread event handler
LPCServerClientThread CServerSocket::OnGetThread(LPCServerClientSocket lpSocket)
{
	return NULL;
}


// Initialize WinSock DLL
VOID InitWinsock()
{
    WORD wVersionRequested;
    WSADATA wsaData;

    wVersionRequested = MAKEWORD(2, 0);

    if (WSAStartup(wVersionRequested, &wsaData) != 0)
        // Return FALSE as we couldn't find a usable WinSock DLL
		throw ESocketWinsock(TS("Unable to initialize winsock dll."));

    /* Confirm that the WinSock DLL supports 2.0 */

    if (LOBYTE(wsaData.wVersion) != 2 || HIBYTE(wsaData.wVersion) != 0) {
        // We couldn't find a usable winsock dll
        WSACleanup();
		throw ESocketDll(TS("Winsock dll version is not 2.0 or higher."));
    }
}

// Deinitialize WinSock DLL
VOID DeinitWinsock()
{
	if (WSACleanup() != 0)
		throw ESocketWinsock(TS("Unable to deinitialize winsock dll."));
}
