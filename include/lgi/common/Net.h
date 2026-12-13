/**
	\file
	\author Matthew Allen
	\date 28/5/1998
	\brief Network sockets classes
	Copyright (C) 1998, <a href="mailto:fret@memecode.com">Matthew Allen</a>
*/

#pragma once

#include "lgi/common/LgiInterfaces.h"
#include "lgi/common/Mem.h"
#include "lgi/common/Containers.h"
#include "lgi/common/Stream.h"
#include "lgi/common/LgiString.h"
#include "lgi/common/Cancel.h"
#include "lgi/common/HashTable.h"
#include "lgi/common/Error.h"

#if defined WIN32
	
	#include "ws2ipdef.h"

#elif defined POSIX

    #include <netinet/in.h>

#elif defined BEOS

	#include <sys/socket.h>
	#include <netdb.h>

#else

typedef int SOCKET;

#endif

#define DEFAULT_TIMEOUT			30

// Standard ports
#define FTP_PORT				21
#define SSH_PORT				22
#define SMTP_PORT				25
#define DNS_PORT				53
#define HTTP_PORT				80
#define HTTPS_PORT				443
#define SMTP_SSL_PORT			465
#define POP3_PORT				110
#define POP3_SSL_PORT			995
#define IMAP_PORT				143
#define IMAP_SSL_PORT			993

// Parameters for passing to LSocket::SetVariant

/// Turn on/off logging. Used with LSocket::SetParameter.
#define LSocket_Log				"Log"
/// Set the progress object. Used with LSocket::SetParameter. Value = (LProgressView*)Prog
#define LSocket_Progress		"Progress"
/// Set the size of the transfer. Used with LSocket::SetParameter. Value = (int)Size
#define LSocket_TransferSize	"TransferSize"
/// Set the type of protocol. Used with LSocket::SetParameter. Value = (char*)Protocol
#define LSocket_Protocol		"Protocol"
#define LSocket_SetDelete		"SetDelete"

// Functions
LgiFunc bool LHaveNetConnection();
LgiExtern LArray<uint32_t> LWhatsMyIp(); // will attempt to put the public ip last..
LgiExtern LString LHostName();
LgiExtern LString LIpToStr(uint32_t ip);
LgiExtern uint32_t LIpToInt(LString str); // Convert IP as string to host order int
LgiExtern uint32_t LHostnameToIp(const char *HostName); // Hostname lookup (DNS), returns IP in host order or 0 on error
LgiExtern void LSetNetworkLog(LStream *log);

class LgiClass LHostnameAsync
{
	struct LHostnameAsyncPriv *d;
public:
	typedef std::function<void(uint32_t ip4, LError &err, uint64_t timeMs)> TCallback;
	LHostnameAsync(const char *host, TCallback callback, int timeoutMs = -1);
	~LHostnameAsync();
	
	static bool UnitTests();
};

/// Get a specific value from a list of headers (as a dynamic string)
LgiFunc char *InetGetHeaderField(const char *Headers, const char *Field, ssize_t Len = -1);
LgiExtern LString LGetHeaderField(LString Headers, const char *Field);

/// Gets a sub field of a header value
LgiFunc char *InetGetSubField(const char *s, const char *Field);
LgiExtern LString LGetSubField(LString HeaderValue, const char *Field);

/// Set a header value
LgiExtern bool LSetHeaderFeild(LString &headers, LString field, LString value, int wrapAt = 76);
LgiFunc bool LHeaderUnitTests();
LgiFunc bool LSocketUnitTests();

/// Make md5 hash
LgiFunc void MDStringToDigest
(
	/// Buffer to receive md5 hash
	unsigned char digest[16],
	/// Input string
	char *Str,
	/// Length of input string or -1 for null terminated
	int Len = -1
);


/// Implementation of a network socket
class LgiClass LSocket :
	public LSocketI,
	virtual public LDom,
	public LStream
{
protected:
	class LSocketImplPrivate *d;

	// Methods
	void Log(const char *Msg, ssize_t Ret, const char *Buf, ssize_t Len);
	bool CreateUdpSocket();

public:
	ssize_t	BytesRead = 0, BytesWritten = 0;

	/// Creates the class
	LSocket(LStreamI *logger = NULL, void *unused_param = NULL);
	
	/// Destroys the class
	~LSocket();

	/// Return log
	LStreamI *GetLog() override;

	/// Gets the active cancellation object
	LCancel *GetCancel() override;

	/// Sets the active cancellation object
	void SetCancel(LCancel *c) override;

	/// Returns the operating system handle to the socket.
	OsSocket Handle(OsSocket Set = INVALID_SOCKET) override;
	OsSocket ReleaseHandle();

	/// Returns true if the internal state of the class is ok
	bool IsOK();
	
	/// Returns the IP address at this end of the socket.
	bool GetLocalIp(char *IpAddr) override;
	
	/// Returns the port at this end of the socket.
	int GetLocalPort() override;
	
	/// Gets the IP address at the remote end of the socket.
	bool GetRemoteIp(uint32_t *IpAddr);
	bool GetRemoteIp(char *IpAddr) override;

	/// Gets the IP address at the remote end of the socket.
	int GetRemotePort() override;

	/// Gets the current timeout for operations in ms
	int GetTimeout() override;

	/// Sets the current timeout for operations in ms
	void SetTimeout(int ms) override;

	/// Returns whether there is data available for reading.
	bool IsReadable(int TimeoutMs = 0) override;

	/// Returns whether there is data available for reading.
	bool IsWritable(int TimeoutMs = 0) override;

	/// Returns if the socket is ready to accept a connection
	bool CanAccept(int TimeoutMs = 0) override;

	/// Returns if the socket is set to block
	bool IsBlocking() override;

	/// Set the socket to block
	void IsBlocking(bool block) override;

	/// Get the send delay setting
	bool IsDelayed() override;

	/// Set the send delay setting
	void IsDelayed(bool Delay) override;

	/// Opens a connection.
	int Open
	(
		/// The name of the remote host.
		const char *HostAddr,
		/// The port on the remote host.
		int Port
	)	override;
	
	/// Returns true if the socket is connected.
	bool IsOpen() override;
	
	/// Closes the connection to the remote host.
	int Close() override;

	/// Sets the SO_REUSEADDR option.
	bool SetReuseAddress(bool reuse) override;

	/// Binds on a given port.
	bool Bind(int Port, bool reuseAddr = true);

	/// Binds and listens on a given port for an incomming connection.
	bool Listen(int Port = 0) override;
	/// Open, connect, to an AF_UNIX socket path.
	bool OpenPath(const char *Path);

	/// Bind to an AF_UNIX socket path.
	bool BindPath(const char *Path);

	/// Bind and listen on an AF_UNIX socket path. Does not remove an existing
	/// name; only the holder of the lock should delete stale names.
	bool ListenPath(const char *Path);
	
	/// Accepts an incomming connection and connects the socket you pass in to the remote host.
	bool Accept
	(
		/// The socket to handle the connection.
		LSocketI *c
	)	override;

	/// \brief Sends data to the remote host.
	/// \return the number of bytes written or <= 0 on error.
	ssize_t Write
	(
		/// Pointer to the data to write
		const void *Data,
		/// Numbers of bytes to write
		ssize_t Len,
		/// Flags to pass to send
		int Flags = 0
	)	override;

	inline ssize_t Write(const LString s) { return LStreamI::Write(s); }

	/// \brief Reads data from the remote host.
	/// \return the number of bytes read or <= 0 on error.
	///
	/// Generally the number of bytes returned is less than the buffer size. Depending on how much data
	/// you are expecting you will need to keep reading until you get and end of field marker or the number
	/// of bytes your looking for.
	ssize_t Read
	(
		/// Pointer to the buffer to write output to
		void *Data,
		/// The length of the receive buffer.
		ssize_t Len,
		/// The flags to pass to recv
		int Flags = 0
	)	override;

	/// Returns the last error or 0.
	int Error(void *Param = nullptr) override;
	LError GetError();
	const char *GetErrorString() override;

	/// Not supported
	int64 GetSize() override { return -1; }
	/// Not supported
	int64 SetSize(int64 Size) override { return -1; }
	/// Not supported
	int64 GetPos() override { return -1; }
	/// Not supported
	int64 SetPos(int64 Pos) override { return -1; }

	/// Gets called when the connection is disconnected
	void OnDisconnect() override;
	
	/// Gets called when data is received.
	void OnRead(char *Data, ssize_t Len) override {}

	/// Gets called when data is sent.
	void OnWrite(const char *Data, ssize_t Len) override {}
	
	/// Gets called when an error occurs.
	void OnError(int ErrorCode, const char *ErrorDescription) override;
	
	/// Gets called when some information is available.
	void OnInformation(const char *Str) override {}
	
	/// Parameter change handler.
	int SetParameter
	(
		/// e.g. #LSocket_Log
		int Param,
		int Value
	) { return false; }

	/// Get UPD mode
	bool GetUdp() override;
	/// Set UPD mode
	void SetUdp(bool isUdp = true) override;
	/// Makes the socket able to broadcast
	void SetBroadcast(bool isBroadcast = true);
	/// Read UPD packet
	int ReadUdp(void *Buffer, int Size, int Flags, uint32_t *Ip = 0, uint16_t *Port = 0) override;
	/// Write UPD packet
	int WriteUdp(void *Buffer, int Size, int Flags, uint32_t Ip, uint16_t Port, int Ttl = 0) override;
	
	bool AddMulticastMember(uint32_t MulticastIp, uint32_t LocalInterface);
	bool SetMulticastInterface(uint32_t Interface);

	// Impl
	LStreamI *Clone() override
	{
		LSocket *s = new LSocket;
		if (s)
			s->SetCancel(GetCancel());
		return s;
	}

	bool GetVariant(const char *Name, LVariant &Value, const char *Array = nullptr) override;

	// Statics

	/// Enumerates the current interfaces
	struct Interface
	{
		LString Name;
		uint32_t Ip4; // Host order...
		uint32_t Netmask4;

		bool IsLoopBack()
		{
			if (Name.Find("Loopback") >= 0)
				return true;

			return Ip4 == 0x7f000001;
		}
		
		bool IsPrivate()
		{
			uint8_t h1 = (Ip4 >> 24) & 0xff;
			if (h1 == 192)
			{
				uint8_t h2 = ((Ip4 >> 16) & 0xff);
				return h2 == 168;
			}
			else if (h1 == 10)
			{
				return true;
			}
			else if (h1 == 172)
			{
				uint8_t h2 = ((Ip4 >> 16) & 0xff);
				return h2 >= 16 && h2 <= 31;
			}
			
			return false;
		}
		
		bool IsLinkLocal()
		{
			uint8_t h1 = (Ip4 >> 24) & 0xff;
			if (h1 == 169)
			{
				uint8_t h2 = ((Ip4 >> 16) & 0xff);
				return h2 == 254;
			}
			
			return false;
		}
	};

	static bool EnumInterfaces(LArray<Interface> &Out);
};

class LgiClass LSocks5Socket : public LSocket
{
	LAutoString Proxy;
	int Port;
	LAutoString UserName;
	LAutoString Password;

protected:
	bool Socks5Connected;

public:
	LSocks5Socket();

	LSocks5Socket &operator=(const LSocks5Socket &s)
	{
		Proxy.Reset(NewStr(s.Proxy));
		UserName.Reset(NewStr(s.UserName));
		Password.Reset(NewStr(s.Password));
		Port = s.Port;
		return *this;
	}

	// Connection
	void SetProxy(char *proxy, int port, char *username, char *password);
	void SetProxy(const LSocks5Socket *s);
	int Open(const char *HostAddr, int port);

	// Server
	bool Listen(int Port) { return false; }
};

#define MAX_UDP_SIZE		512

class LUdpListener : public LSocket
{
protected:
	LArray<uint32_t> IntfIps;
	uint32_t MulticastIp = 0;
	uint16_t Port = 0;
	LStream *Log = nullptr;

	LString Context;

public:
	bool Status = false;

	/*	
	If this isn't working on Linux, most likely it's a firewall issue.	
	For instance if you are running 'ufw' as your firewall you could allow packets through with:
	
		sudo ufw allow ${port}/udp	
	*/
	LUdpListener(LArray<uint32_t> &interface_ips, uint32_t mc_ip, uint16_t port, LStream *log = NULL) :
		IntfIps(interface_ips),
		MulticastIp(mc_ip),
		Port(port),
		Log(log)
	{
		SetUdp(true);

		struct sockaddr_in addr;
		ZeroObj(addr);
		addr.sin_family = AF_INET;
		addr.sin_port = htons(port);
		#ifdef WINDOWS
			addr.sin_addr.S_un.S_addr = INADDR_ANY;
		#elif defined(MAC)
			addr.sin_addr.s_addr = htonl(mc_ip);
		#else
			addr.sin_addr.s_addr = INADDR_ANY;
		#endif

		SetReuseAddress(true);

		Context = "LUdpListener.bind";
		Status = bind(Handle(), (struct sockaddr*)&addr, sizeof(addr)) == 0;
		if (!Status)
		{
			LError err(
				#ifdef WIN32
				WSAGetLastError());
				#else
				errno);
				#endif
			OnError(err.GetCode(), err.GetMsg());
			LgiTrace("Error: bind on %s:%i - %s\n", LIpToStr(ntohl(addr.sin_addr.s_addr)).Get(), port, err.ToString().Get());
		}

		if (mc_ip)
		{
			Context = "LUdpListener.AddMulticastMember";
			for (auto ip: interface_ips)
				AddMulticastMember(mc_ip, ip);
		}
	}

	bool ReadPacket(LString &d, uint32_t &Ip, uint16_t &Port)
	{
		char Data[2048];
		int Rd = ReadUdp(Data, sizeof(Data), 0, &Ip, &Port);
		if (Rd <= 0)
			return false;

		d.Set(Data, Rd);
		return true;
	}

	void OnError(int ErrorCode, const char *ErrorDescription)
	{
		LString s;
		if (Context)
			s.Printf("Error: %s - 0x%x, %s\n", Context.Get(), ErrorCode, ErrorDescription);
		else
			s.Printf("Error: 0x%x, %s\n", ErrorCode, ErrorDescription);
		if (Log)
			Log->Print("%s", s.Get());
		else
			LgiTrace("%s", s.Get());
	}
};

class LUdpBroadcast : public LSocket
{
	uint32_t SelectIf;

public:
	LUdpBroadcast(uint32_t selectIf) : SelectIf(selectIf)
	{
        SetBroadcast();
		SetUdp(true);
	}

	bool BroadcastPacket(LString Data, uint32_t Ip, uint16_t Port)
	{
		return BroadcastPacket(Data.Get(), Data.Length(), Ip, Port);
	}

	bool BroadcastPacket(void *Ptr, size_t Size, uint32_t Ip, uint16_t Port)
	{
		if (Size > MAX_UDP_SIZE)
			return false;
		
		if (SelectIf)
		{
			struct in_addr addr;
			addr.s_addr = htonl(SelectIf);
			auto r = setsockopt(Handle(), IPPROTO_IP, IP_MULTICAST_IF, (char*)&addr, sizeof(addr));
			if (r)
				LgiTrace("%s:%i - set IP_MULTICAST_IF for '%s' failed: %i\n", _FL, LIpToStr(SelectIf).Get(), r);
			SelectIf = 0;
		}
		
		uint32_t BroadcastIp = Ip;
		#if 0
		LgiTrace("Broadcast %i.%i.%i.%i\n", 
			(BroadcastIp >> 24) & 0xff,
			(BroadcastIp >> 16) & 0xff,
			(BroadcastIp >> 8) & 0xff,
			(BroadcastIp) & 0xff);
		#endif
		int wr = WriteUdp(Ptr, (int)Size, 0, BroadcastIp, Port);
		return wr == Size;
	}
};

// Select wrapper class..
class LgiClass LSelect
{
protected:
	LArray<LSocketI*> s;
	int Select(LArray<LSocketI*> &Results, bool Rd, bool Wr, int TimeoutMs);

public:
	LSelect(LSocket *sock = nullptr);
	
	LSelect &operator +=(LSocketI *sock);
	
	LArray<LSocketI*> Readable(int Timeout = -1);
	LArray<LSocketI*> Writable(int Timeout = -1);
};
