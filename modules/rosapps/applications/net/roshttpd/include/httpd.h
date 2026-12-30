/*
 * COPYRIGHT:   See COPYING in the top level directory
 * PROJECT:     ReactOS HTTP Daemon
 * FILE:        include/httpd.h
 */
#ifndef __HTTPD_H
#define __HTTPD_H

#include <socket.h>
#include <thread.h>
#include <http.h>

#define HTTPD_START     WM_USER + 1
#define HTTPD_STOP      WM_USER + 2
#define HTTPD_SUSPEND   WM_USER + 3
#define HTTPD_RESUME    WM_USER + 4

// A connection that sends no whole request in this time is closed
#define HTTPD_IDLE_MS   30000
// The buffer of a file being sent
#define HTTPD_FILE_BUFFER 16384

enum HTTPdState {
    hsStopped = 0,
    hsRunning,
    hsSuspended
};

class CHttpDaemon;

// One request per connection: the connection is closed after the answer
class CHttpClient : public CServerClientSocket {
public:
	CHttpClient();
    CHttpClient(LPCServerSocket lpServerSocket);
	virtual void OnRead();
	//virtual void OnWrite();
	virtual void OnClose();
    BOOL Done();
    HANDLE ThreadHandle;
    DWORD ThreadId;
    CHttpParser Parser;
    void ProcessRequest();
    void SendFile(LPCSTR lpsFilename, BOOL bHeadOnly);
    void Report(LPCSTR lpsCode, LPCSTR lpsStr);
    void Redirect(LPCSTR lpsLocation);
private:
    BOOL GetResource(LPSTR lpsResource, UINT nLength);
    void Log(LPCSTR lpsStatus);
	BOOL bStop;
	BOOL bDone;
	LPSTR lpsBuffer;
	LONG nBufferSize;
	unsigned long long nTotalRead;
	unsigned long long nFileSize;
    HANDLE hFile;
};
typedef CHttpClient* LPCHttpClient;

class CHttpClientThread : public CServerClientThread {
public:
	CHttpClientThread() {};
	CHttpClientThread(LPCServerClientSocket Socket);
	virtual void Execute();
};
typedef CHttpClientThread* LPCHttpClientThread;

class CHttpDaemon : public CServerSocket {
public:
    CHttpDaemon();
    virtual ~CHttpDaemon();
	HTTPdState GetState() const;
	virtual BOOL Start();
	virtual BOOL Stop();
	virtual LPCServerClientSocket OnGetSocket(LPCServerSocket lpServerSocket);
	virtual LPCServerClientThread OnGetThread(LPCServerClientSocket Socket);
	virtual void OnAccept(LPCServerClientThread lpThread);
private:
	HTTPdState State;
};
typedef CHttpDaemon* LPCHttpDaemon;

class CHttpDaemonThread : public CThread {
public:
	CHttpDaemonThread() {};
	virtual void Execute();
private:
	CHttpDaemon *Daemon;
};
typedef CHttpDaemonThread* LPCHttpDaemonThread;

#endif /* __HTTPD_H */
