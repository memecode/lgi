/*hdr
**		FILE:			OpenSSLSocket.cpp
**		AUTHOR:			Matthew Allen
**		DATE:			24/9/2004
**		DESCRIPTION:	Open SSL wrapper socket
**
**		Copyright (C) 2004-2014, Matthew Allen
**				fret@memecode.com
**
*/

#include <stdio.h>
#ifdef WINDOWS
	#pragma comment(lib,"Ws2_32.lib")
#else
	#include <unistd.h>
	#include <fcntl.h>
	#include <poll.h>
#endif

#include "lgi/common/Lgi.h"
#include "lgi/common/OpenSSLSocket.h"
#include <openssl/rand.h>
#ifdef WIN32
	#include <mmsystem.h>
#endif
#include "lgi/common/Variant.h"
#include "lgi/common/Net.h"
#include "lgi/common/Json.h"
#ifdef WINDOWS
	#include <wincrypt.h>
	#pragma comment(lib, "Crypt32.lib")
	// wincrypt.h defines X509_NAME as a CryptoAPI constant, which clashes with OpenSSL's X509_NAME type
	#undef X509_NAME
#endif

#define PATH_OFFSET					"../"

#if OPENSSL_VERSION_NUMBER >= 0x10100000L
	#define DEFAULT_METHOD				TLS_server_method()
#else
	#define DEFAULT_METHOD				SSLv23_server_method()
#endif
// Alternative methods if needed:
// #define DEFAULT_METHOD			SSLv23_server_method()
// #define DEFAULT_METHOD			SSLv3_server_method()

#ifdef WINDOWS
#define SystemErrorCode				WSAGetLastError()
typedef int socklen_t;
#else
#define SystemErrorCode				errno
#endif

static bool SetSocketBlockingMode(OsSocket sock, bool blocking)
{
	if (!ValidSocket(sock))
		return false;

	#if defined WIN32
		ulong nonBlocking = blocking ? 0 : 1;
		return ioctlsocket(sock, FIONBIO, &nonBlocking) == 0;
	#else
		auto flags = fcntl(sock, F_GETFL, 0);
		if (flags < 0)
			return false;
		if (blocking)
			flags &= ~O_NONBLOCK;
		else
			flags |= O_NONBLOCK;
		return fcntl(sock, F_SETFL, flags) == 0;
	#endif
}

static OsSocket OpenSslSocketHandle(int socketFd)
{
	#ifdef WINDOWS
	if (socketFd == -1)
		return INVALID_SOCKET;
	return (OsSocket)(uint32_t)socketFd;
	#else
	return socketFd;
	#endif
}

LString LibName(const char *Fmt)
{
	LString s;
	#if defined(HAIKU)
		s = LString(Fmt).Strip(".");
	#elif defined(OPENSSL_SHLIB_VERSION)
		s.Printf(Fmt, OPENSSL_SHLIB_VERSION);
	#elif defined(MAC)
		s.Printf(Fmt, 3);
	#else
		s.Printf(Fmt, 1);
	#endif
	#ifdef _WIN64
		s += "-x64";
	#endif
	return s;
}

#ifdef WIN32
	#define SSL_LIBRARY			LibName("libssl-%i")
	#define EAY_LIBRARY			LibName("libcrypto-%i")
#elif defined(LINUX)
	// Building openssl on linux:
	//	git clone https://github.com/openssl/openssl.git
	//	cd openssl
	//	./config
	//	make -j8
	#define SSL_LIBRARY			LibName("libssl.so.%i")
#else
	// Building openssl on mac:
	//	./configure darwin64-x86_64-cc -mmacosx-version-min=10.10
	#define SSL_LIBRARY			LibName("libssl.%i")
#endif

#define HasntTimedOut()			( \
									(To < 0) || (LCurrentTime() - Start < To) \
									&& \
									!d->Cancel->IsCancelled() \
								)

static const char*
	MinimumVersion1				= "1.1.1j";
static const char*
	MinimumVersion3				= "3.0.1";

void
SSL_locking_function(int mode, int n, const char *file, int line);

unsigned long
SSL_id_function();

class LibSSL : public LLibrary
{
public:
	LibSSL()
	{
		#if defined MAC
			char p[MAX_PATH_LEN];
			LMakePath(p, sizeof(p), LGetExeFile(), LString("Contents/Frameworks/") + SSL_LIBRARY);
			if (!Load(p))
				LgiTrace("%s:%i - Failed to load '%s'\n", _FL, p);
		#elif defined LINUX
			char p[MAX_PATH_LEN];
			if (LMakePath(p, sizeof(p), LGetExePath(), SSL_LIBRARY))
			{
				if (LFileExists(p))
				{
					auto result = Load(p);
					LgiTrace("%s:%i - Local SSL '%s' = %i\n", _FL, p, result);
				}
				else
				{
					// LgiTrace("%s:%i - No local SSL library '%s'\n", _FL, p);
				}
			}
		#endif

		if (!IsLoaded())
			Load(SSL_LIBRARY);

		if (!IsLoaded())
		{
			#ifdef WIN32
				char p[MAX_PATH_LEN], leaf[32];
				int bits = sizeof(size_t)*8;
				sprintf_s(leaf, sizeof(leaf), "OpenSSL-Win%i", bits);
				LMakePath(p, sizeof(p), LGetSystemPath(LSP_USER_APPS, bits), leaf);
				auto prev = FileDev->GetCurrentFolder();
				FileDev->SetCurrentFolder(p);
				LMakePath(p, sizeof(p), p, SSL_LIBRARY);
				auto loaded = Load(p);
				FileDev->SetCurrentFolder(prev);
			#elif defined MAC
				Load("/opt/local/lib/libssl.dylib");
			#else
				// Try the plain name:
				Load("libssl.so");
			#endif
		}
	}

	#if OPENSSL_VERSION_NUMBER >= 0x10100000L
		DynFunc0(int, OPENSSL_library_init);
		DynFunc0(int, OPENSSL_load_error_strings);
		DynFunc2(int, OPENSSL_init_ssl, uint64_t, opts, const OPENSSL_INIT_SETTINGS *, settings);
		DynFunc0(const SSL_METHOD *, TLS_method);
		DynFunc0(const SSL_METHOD *, TLS_server_method);
	#else
		DynFunc0(int, SSL_library_init);
		DynFunc0(int, SSL_load_error_strings);
		DynFunc0(SSL_METHOD*, SSLv23_server_method);
		DynFunc0(SSL_METHOD*, SSLv3_server_method);
	#endif
	// Resolved through GetAddress, so builds against 1.0.x headers can still
	// call TLS_client_method when the loaded library is >= 1.1.0.
	DynFunc0(const SSL_METHOD *, TLS_client_method);
	#if OPENSSL_VERSION_NUMBER < 0x10100000L
		// SSLv23_client_method is a macro alias of TLS_client_method on 1.1+.
		DynFunc0(SSL_METHOD*, SSLv23_client_method);
	#endif
	DynFunc1(int, SSL_open, SSL*, s);
	DynFunc1(int, SSL_connect, SSL*, s);
	DynFunc4(long, SSL_ctrl, SSL*, ssl, int, cmd, long, larg, void*, parg);
	DynFunc1(int, SSL_shutdown, SSL*, s);
	DynFunc1(int, SSL_free, SSL*, ssl);
	DynFunc1(int, SSL_get_fd, const SSL *, s);
	DynFunc2(int, SSL_set_fd, SSL*, s, int, fd);
	DynFunc1(SSL*, SSL_new, SSL_CTX*, ctx);
	DynFunc1(BIO*, BIO_new_ssl_connect, SSL_CTX*, ctx);
	// SSL_get_peer_certificate is a macro in OpenSSL 3.x (=> SSL_get1_peer_certificate);
	// Undef so DynFunc stringifies and looks up the real 3.x exported symbol.
	#ifdef SSL_get_peer_certificate
		#undef SSL_get_peer_certificate
		DynFunc1(X509*, SSL_get1_peer_certificate, SSL*, s);
		#define SSL_get_peer_certificate SSL_get1_peer_certificate
	#else
		DynFunc1(X509*, SSL_get_peer_certificate, SSL*, s);
	#endif
	DynFunc3(int, SSL_set_verify, SSL*, s, int, mode, SSL_verify_cb, callback);
	DynFunc1(int, SSL_set_connect_state, SSL*, s);
	DynFunc1(int, SSL_set_accept_state, SSL*, s);
	DynFunc2(int, SSL_get_error, SSL*, s, int, ret_code);
	DynFunc3(int, SSL_set_bio, SSL*, s, BIO*, rbio, BIO*, wbio);
	DynFunc3(int, SSL_write, SSL*, ssl, const void*, buf, int, num);
	DynFunc3(int, SSL_read, SSL*, ssl, const void*, buf, int, num);
	DynFunc1(int, SSL_pending, SSL*, ssl);
	DynFunc1(int, SSL_has_pending, SSL*, ssl);
	DynFunc1(BIO *,	SSL_get_rbio, const SSL *, s);
	DynFunc1(BIO *,	SSL_get_wbio, const SSL *, s);
	DynFunc1(int, SSL_accept, SSL *, ssl);
	DynFunc3(int, SSL_peek, SSL*, ssl, void*, buf, int, num);
	DynFunc1(SSL_SESSION*, SSL_get1_session, SSL*, s);
	DynFunc2(int, SSL_set_session, SSL*, s, SSL_SESSION*, session);
	DynFunc1(int, SSL_session_reused, SSL*, s);
	void SSL_SESSION_free(SSL_SESSION *session)
	{
		typedef void (CALL_TYPE *p_SSL_SESSION_free)(SSL_SESSION*);
		auto p = (p_SSL_SESSION_free) GetAddress("SSL_SESSION_free");
		if (p)
			p(session);
	}
	
  	DynFunc1(SSL_CTX*, SSL_CTX_new, const SSL_METHOD*, meth);	
	DynFunc3(int, SSL_CTX_load_verify_locations, SSL_CTX*, ctx, const char*, CAfile, const char*, CApath);
	DynFunc3(int, SSL_CTX_use_certificate_file, SSL_CTX*, ctx, const char*, file, int, type);
	DynFunc2(int, SSL_CTX_use_certificate_chain_file, SSL_CTX*, ctx, const char*, file);
	DynFunc3(int, SSL_CTX_use_PrivateKey_file, SSL_CTX*, ctx, const char*, file, int, type);
	DynFunc1(int, SSL_CTX_set_default_verify_paths, SSL_CTX*, ctx);
	DynFunc1(X509_STORE*, SSL_CTX_get_cert_store, SSL_CTX*, ctx);
	DynFunc2(int, SSL_CTX_set_cipher_list, SSL_CTX*, ctx, const char*, str);
	DynFunc1(int, SSL_CTX_check_private_key, const SSL_CTX*, ctx);
	DynFunc1(int, SSL_CTX_free, SSL_CTX*, ctx);
	DynFunc4(long, SSL_CTX_ctrl, SSL_CTX*, ctx, int, cmd, long, arg1, void*, arg2);
	DynFunc2(int, SSL_CTX_set_ciphersuites, SSL_CTX*, ctx, const char*, str);
	DynFunc2(int, SSL_set1_host, SSL*, s, const char*, hostname);
	DynFunc1(long, SSL_get_verify_result, const SSL*, s);
	DynFunc0(int, SSL_get_ex_data_X509_STORE_CTX_idx);
	DynFunc3(int, SSL_set_ex_data, SSL*, ssl, int, idx, void*, data);
	DynFunc2(void*, SSL_get_ex_data, const SSL*, ssl, int, idx);

#ifdef WIN32
// If this is freaking you out then good... openssl-win32 ships 
// in 2 DLL's and on Linux everything is 1 shared object. Thus
// the code reflects that.
};

class LibEAY : public LLibrary
{
public:
	LibEAY() : LLibrary(EAY_LIBRARY)
	{
		if (!IsLoaded())
		{
			#ifdef WIN32
				char p[MAX_PATH_LEN], leaf[32];
				int bits = sizeof(size_t)*8;
				sprintf_s(leaf, sizeof(leaf), "OpenSSL-Win%i", bits);
				LMakePath(p, sizeof(p), LGetSystemPath(LSP_USER_APPS, bits), leaf);
				auto prev = FileDev->GetCurrentFolder();
				FileDev->SetCurrentFolder(p);
				LMakePath(p, sizeof(p), p, EAY_LIBRARY);
				auto loaded = Load(p);
				FileDev->SetCurrentFolder(prev);
			#endif
		}
	}
#endif

	typedef void (*locking_callback)(int mode,int type, const char *file,int line);
	typedef unsigned long (*id_callback)();

	DynFunc1(BIO*, BIO_new, BIO_METHOD*, type);
	DynFunc2(BIO*, BIO_new_ssl, SSL_CTX*, ctx, int, client);
	DynFunc0(BIO_METHOD*, BIO_s_socket);
	DynFunc0(BIO_METHOD*, BIO_s_mem);
	DynFunc0(const BIO_METHOD *, BIO_f_ssl);
	DynFunc1(BIO*, BIO_new_connect, char *, host_port);
	DynFunc4(long, BIO_ctrl, BIO*, bp, int, cmd, long, larg, void*, parg);
	DynFunc4(long, BIO_int_ctrl, BIO *, bp, int, cmd, long, larg, int, iarg);
	DynFunc3(int, BIO_read, BIO*, b, void*, data, int, len);
	DynFunc3(int, BIO_write, BIO*, b, const void*, data, int, len);
	DynFunc1(int, BIO_free, BIO*, a);
	DynFunc1(int, BIO_free_all, BIO*, a);
	DynFunc2(int, BIO_test_flags, const BIO *, b, int, flags);
	DynFunc1(int,  BIO_get_retry_reason, BIO *, bio);


	DynFunc0(int, ERR_load_BIO_strings);
	#if OPENSSL_VERSION_NUMBER < 0x10100000L
		DynFunc0(int, ERR_free_strings);
		DynFunc0(int, EVP_cleanup);
		DynFunc0(int, OPENSSL_add_all_algorithms_noconf);
		DynFunc1(int, CRYPTO_set_locking_callback, locking_callback, func);
		DynFunc1(int, CRYPTO_set_id_callback, id_callback, func);
		DynFunc0(int, CRYPTO_num_locks);
		DynFunc1(const char *, SSLeay_version, int, type);
	#else
		DynFunc2(int, OPENSSL_init_crypto, uint64_t, opts, const OPENSSL_INIT_SETTINGS *, settings);
		DynFunc1(const char *, OpenSSL_version, int, type);
	#endif
	DynFunc1(const char *, ERR_lib_error_string, unsigned long, e);
	DynFunc1(const char *, ERR_func_error_string, unsigned long, e);
	DynFunc1(const char *, ERR_reason_error_string, unsigned long, e);
	DynFunc1(int, ERR_print_errors, BIO *, bp);

	DynFunc3(char*, X509_NAME_oneline, X509_NAME*, a, char*, buf, int, size);
	DynFunc1(X509_NAME*, X509_get_subject_name, X509*, a);
	DynFunc1(X509_NAME*, X509_get_issuer_name, X509*, a);
	DynFunc6(int, CRYPTO_get_ex_new_index, int, class_index, long, argl, void*, argp, CRYPTO_EX_new*, new_func, CRYPTO_EX_dup*, dup_func, CRYPTO_EX_free*, free_func);
	DynFunc2(void*, X509_STORE_CTX_get_ex_data, const X509_STORE_CTX*, ctx, int, idx);
	DynFunc1(int, X509_STORE_CTX_get_error, const X509_STORE_CTX*, ctx);
	DynFunc1(int, X509_STORE_CTX_get_error_depth, const X509_STORE_CTX*, ctx);
	DynFunc1(X509*, X509_STORE_CTX_get_current_cert, const X509_STORE_CTX*, ctx);
	DynFunc4(int, X509_digest, const X509*, data, const EVP_MD*, type, unsigned char*, md, unsigned int*, len);
	DynFunc0(const EVP_MD*, EVP_sha256);
	DynFunc1(int, X509_free, X509*, a);
	DynFunc1(const char*, X509_verify_cert_error_string, long, n);
	DynFunc3(X509*, d2i_X509, X509**, px, const unsigned char**, in, long, len);
	DynFunc2(int, i2d_X509, const X509*, a, unsigned char**, out);
	DynFunc2(int, X509_STORE_add_cert, X509_STORE*, store, X509*, x);
	DynFunc0(X509_STORE_CTX*, X509_STORE_CTX_new);
	DynFunc4(int, X509_STORE_CTX_init, X509_STORE_CTX*, ctx, X509_STORE*, store, X509*, x509, STACK_OF(X509)*, untrustedChain);
	DynFunc1(int, X509_verify_cert, X509_STORE_CTX*, ctx);
	DynFunc1(int, X509_STORE_CTX_free, X509_STORE_CTX*, ctx);

	DynFunc2(char*, ERR_error_string, unsigned long, e, char*, buf);
	DynFunc0(unsigned long, ERR_get_error);

	DynFunc2(int, RAND_bytes, unsigned char *, buf, int, num);
};

typedef LArray<int> SslVer;

SslVer ParseSslVersion(const char *v)
{
	auto t = LString(v).SplitDelimit(".");
	SslVer out;
	for (unsigned i=0; i<t.Length(); i++)
	{
		char *c = t[i];
		if (IsDigit(*c))
		{
			out.Add(atoi(c));
			while (*c && IsDigit(*c))
				c++;
		}
		
		if (IsAlpha(*c))
		{
			int Idx = 0;
			while (IsAlpha(*c))
			{
				Idx += ToLower(*c) - 'a';
				c++;
			}
			out.Add(Idx);
		}
	}
	return out;
}

int CompareSslVersion(SslVer &a, SslVer &b)
{
	for (unsigned i=0; i<a.Length() && i<b.Length(); i++)
	{
		int Diff = a[i] - b[i];
		if (Diff)
			return Diff;
	}
	
	return 0;
}

bool operator <(SslVer &a, SslVer &b)
{
	return CompareSslVersion(a, b) < 0;
}

bool operator >(SslVer &a, SslVer &b)
{
	return CompareSslVersion(a, b) > 0;
}

static const char *FileLeaf(const char *f)
{
	const char *l = strrchr(f, DIR_CHAR);
	return l ? l + 1 : f;
}

static void NormalizeTlsHost(const char *in, char *out, size_t outSize)
{
	if (!out || outSize == 0)
		return;

	out[0] = 0;
	if (!ValidStr(in))
		return;

	const char *host = in;
	if (auto scheme = strstr(host, "://"))
		host = scheme + 3;

	if (auto at = strrchr(host, '@'))
		host = at + 1;

	auto len = strcspn(host, "/?#");
	if (len >= outSize)
		len = outSize - 1;

	memcpy(out, host, len);
	out[len] = 0;
	if (!out[0])
		return;

	// Handle bracketed IPv6 host forms like [::1]:443.
	if (out[0] == '[')
	{
		if (auto close = strchr(out, ']'))
		{
			auto v6Len = (size_t) (close - (out + 1));
			memmove(out, out + 1, v6Len);
			out[v6Len] = 0;
		}
		return;
	}

	// If this is host:port (single ':' and numeric suffix), strip the port.
	char *firstColon = strchr(out, ':');
	char *lastColon = strrchr(out, ':');
	if (lastColon && firstColon == lastColon)
	{
		bool numericPort = lastColon[1] != 0;
		for (char *p = lastColon + 1; *p; p++)
		{
			if (!IsDigit(*p))
			{
				numericPort = false;
				break;
			}
		}
		if (numericPort)
			*lastColon = 0;
	}
}

#undef _FL
#define _FL FileLeaf(__FILE__), __LINE__

LString toString(LArray<int> &a)
{
	LString::Array s;
	for (auto i: a)
		s.New().Printf("%i", i);
	return LString(".").Join(s);
}

class OpenSSL :
	#ifdef WINDOWS
	public LibEAY,
	#endif
	public LibSSL,
	public LMutex
{
	SSL_CTX *Server;
	LString ServerCertFile;
	LString ServerKeyFile;

public:
	SSL_CTX *Client;
	int VerifyDataIndex = -1;
	LArray<LMutex*> Locks;
	LString ErrorMsg;

	bool IsLoaded()
	{
		return LibSSL::IsLoaded()
			#ifdef WINDOWS
			&& LibEAY::IsLoaded()
			#endif
			;
	}

	#ifdef WINDOWS
		// OpenSSL can't fetch missing intermediates; CryptoAPI can, from the AIA
		// URL on the leaf certificate. Adds whatever the chain engine found to
		// the OpenSSL store so later connections skip the fetch, then re-verifies
		// the leaf with the completed chain.
		long VerifyChainWithAia(X509 *leaf)
		{
			unsigned char *der = NULL;
			int derLen = i2d_X509(leaf, &der);
			if (derLen <= 0 || !der)
				return X509_V_ERR_UNSPECIFIED;

			PCCERT_CONTEXT leafCtx = CertCreateCertificateContext(X509_ASN_ENCODING, der, derLen);
			free(der);
			if (!leafCtx)
				return X509_V_ERR_UNSPECIFIED;

			X509_STORE *store = SSL_CTX_get_cert_store(Client);
			HCERTSTORE rootStore = CertOpenSystemStoreA(0, "ROOT");
			long result = X509_V_ERR_UNSPECIFIED;

			CERT_CHAIN_PARA chainPara = {};
			chainPara.cbSize = sizeof(chainPara);
			PCCERT_CHAIN_CONTEXT chainCtx = NULL;
			if (store && rootStore && CertGetCertificateChain(NULL, leafCtx, NULL, rootStore,
				&chainPara, 0, NULL, &chainCtx))
			{
				if (chainCtx->cChain > 0)
				{
					// The first chain is the best one, leaf to root.
					PCERT_SIMPLE_CHAIN best = chainCtx->rgpChain[0];
					for (unsigned i = 1; i < best->cElement; i++) // skip the leaf itself
					{
						PCCERT_CONTEXT elCtx = best->rgpElement[i]->pCertContext;
						const unsigned char *encoded = elCtx->pbCertEncoded;
						X509 *x509 = d2i_X509(NULL, &encoded, elCtx->cbCertEncoded);
						if (x509)
						{
							X509_STORE_add_cert(store, x509);
							X509_free(x509);
						}
					}

					X509_STORE_CTX *vctx = X509_STORE_CTX_new();
					if (vctx)
					{
						if (X509_STORE_CTX_init(vctx, store, leaf, NULL))
							result = X509_verify_cert(vctx) == 1 ? X509_V_OK : X509_STORE_CTX_get_error(vctx);
						X509_STORE_CTX_free(vctx);
					}
				}
				CertFreeCertificateChain(chainCtx);
			}

			if (rootStore)
				CertCloseStore(rootStore, 0);
			CertFreeCertificateContext(leafCtx);
			return result;
		}
	#endif
	
	bool InitLibrary(SslSocket *sock)
	{
		LStringPipe Err;
		LArray<int> Ver;
		LArray<int> MinimumVer1 = ParseSslVersion(MinimumVersion1);
		LArray<int> MinimumVer3 = ParseSslVersion(MinimumVersion3);
		LArray<int> *MinVer = NULL;
		LString::Array t;
		int Len = 0;
		const char *v = NULL;
		const SSL_METHOD *method = NULL;

		if (!IsLoaded())
		{
			#ifdef EAY_LIBRARY
			Err.Print("%s:%i - SSL libraries missing (%s, %s)\n", _FL, SSL_LIBRARY.Get(), EAY_LIBRARY.Get());
			#else
			Err.Print("%s:%i - SSL library missing (%s)\n", _FL, SSL_LIBRARY.Get());
			#endif
			goto OnError;
		}
		
		SSL_library_init();
		SSL_load_error_strings();
		ERR_load_BIO_strings();
		OpenSSL_add_all_algorithms();
		
		Len = CRYPTO_num_locks();
		Locks.Length(Len);
		CRYPTO_set_locking_callback(SSL_locking_function);
		CRYPTO_set_id_callback(SSL_id_function);

		v = SSLeay_version(SSLEAY_VERSION);
		if (!v)
		{
			Err.Print("%s:%i - SSLeay_version failed.\n", _FL);
			goto OnError;
		}

		t = LString(v).SplitDelimit(" ");
		if (t.Length() < 2)
		{
			Err.Print("%s:%i - SSLeay_version: no version\n", _FL);
			goto OnError;
		}

		Ver = ParseSslVersion(t[1]);
		if (Ver.Length() < 3)
		{
			Err.Print("%s:%i - SSLeay_version: not enough tokens\n", _FL);
			goto OnError;
		}

		if (Ver[0] == 1)
			MinVer = &MinimumVer1;
		else if (Ver[0] == 3)
			MinVer = &MinimumVer3;
		if (MinVer && Ver < *MinVer)
		{
			#if WINDOWS
			char FileName[MAX_PATH_LEN] = "";
			DWORD r = GetModuleFileNameA(LibEAY::Handle(), FileName, sizeof(FileName));
			#endif

			Err.Print("%s:%i - SSL version '%s' is too old (minimum '%s')\n"
				#if WINDOWS
				"%s\n"
				#endif
				, _FL,
				t[1].Get(),
				toString(*MinVer).Get()
				#if WINDOWS
				,FileName
				#endif
				);
			goto OnError;
		}
		
		// Dispatch on the runtime library version (Ver), not the header version
		// this was compiled against. With MinimumVersion1 at 1.1.1j, the loaded
		// library is always new enough for TLS_client_method, but the runtime
		// check keeps ancient 1.0.x loads working via SSLv23_client_method.
		if (Ver[0] > 1 || (Ver[0] == 1 && Ver[1] >= 1))
			method = TLS_client_method();
		else
			method = SSLv23_client_method();
		Client = SSL_CTX_new(method);
		if (!Client)
		{
			long e = ERR_get_error();
			char *Msg = ERR_error_string(e, 0);
			
			Err.Print("%s:%i - SSL_CTX_new(client) failed with '%s' (%i)\n", _FL, Msg, e);
			goto OnError;
		}

		VerifyDataIndex = CRYPTO_get_ex_new_index(CRYPTO_EX_INDEX_SSL, 0, NULL, NULL, NULL, NULL);

		if (!SSL_CTX_set_default_verify_paths(Client))
		{
			long e = ERR_get_error();
			char *Msg = ERR_error_string(e, 0);
			Err.Print("%s:%i - SSL_CTX_set_default_verify_paths failed with '%s' (%i)\n", _FL, Msg ? Msg : "unknown", e);
			goto OnError;
		}

		#ifdef WINDOWS
		{
			// OpenSSL doesn't know about the Windows certificate store, so without
			// this the default verify paths above find no CA certs on most Windows
			// installs and every TLS connection fails with
			// "unable to get local issuer certificate".
			X509_STORE *store = SSL_CTX_get_cert_store(Client);
			static const char *SysStoreNames[] = { "ROOT", "CA" };
			for (auto storeName : SysStoreNames)
			{
				HCERTSTORE sysStore = CertOpenSystemStoreA(0, storeName);
				if (!sysStore)
					continue;

				PCCERT_CONTEXT certCtx = NULL;
				while ((certCtx = CertEnumCertificatesInStore(sysStore, certCtx)) != NULL)
				{
					const unsigned char *encoded = certCtx->pbCertEncoded;
					X509 *x509 = d2i_X509(NULL, &encoded, certCtx->cbCertEncoded);
					if (x509)
					{
						X509_STORE_add_cert(store, x509);
						X509_free(x509);
					}
				}

				CertCloseStore(sysStore, 0);
			}
		}
		#endif
		
		return true;

	OnError:
		ErrorMsg = Err.NewLStr();
		if (sock)
			sock->DebugTrace("%s\n", ErrorMsg.Get());
		return false;
	}

	OpenSSL() : LMutex("OpenSSL")
	{
		Client = NULL;
		Server = NULL;
	}

	~OpenSSL()
	{
		if (Client)
		{
			SSL_CTX_free(Client);
			Client = NULL;
		}
		if (Server)
		{
			SSL_CTX_free(Server);
			Server = NULL;
		}
		Locks.DeleteObjects();
	}
	
	SSL_CTX *GetServer(SslSocket *sock, const char *CertFile, const char *KeyFile)
	{
		auto Library = this;
		LMutex::Auto lock(this, _FL);
		LString certFile = CertFile ? CertFile : "";
		LString keyFile = KeyFile ? KeyFile : "";
		
		if (Server && (!ServerCertFile.Equals(certFile) || !ServerKeyFile.Equals(keyFile)))
		{
			Library->SSL_CTX_free(Server);
			Server = nullptr;
		}

		auto handleErr = [&](const char *file, int line, const char *msg)
		{
			if (sock)
			{
				long e = Library->ERR_get_error();
				auto errMsg = LString::Fmt("%s: %s (%i)", msg, Library->ERR_error_string(e, 0), e);
				LgiTrace("%s:%i - %s\n", file, line, errMsg.Get());
				LgiTrace("	certFile='%s'\n", certFile.Get());
				LgiTrace("	keyFile='%s'\n", keyFile.Get());
				sock->DebugTrace("%s:%i - %s\n", file, line, errMsg.Get());
			}
		};
		
		if (!Server)
		{
			bool status = false;
			bool credentialsLoaded = true;
			
			Server = Library->SSL_CTX_new(DEFAULT_METHOD);
			if (!Server)
			{
				handleErr(_FL, "SSL_CTX_new failed");
				return nullptr;
			}
			
			// Load certificate and key FIRST before configuring ciphers
			if (CertFile)
			{
				int certStatus;
				if (Stristr(CertFile, "fullchain"))
					certStatus = Library->SSL_CTX_use_certificate_chain_file(Server, CertFile);
				else
					certStatus = Library->SSL_CTX_use_certificate_file(Server, CertFile, SSL_FILETYPE_PEM);
				if (certStatus != 1)
				{
					credentialsLoaded = false;
					handleErr(_FL, "Failed to load certificate file");
				}
				else if (sock)
					sock->DebugTrace("Loading certificate '%s' -> %i\n", CertFile, certStatus);
			}
			if (KeyFile)
			{
				int keyStatus = Library->SSL_CTX_use_PrivateKey_file(Server, KeyFile, SSL_FILETYPE_PEM);
				if (keyStatus != 1)
				{
					credentialsLoaded = false;
					handleErr(_FL, "Failed to load private key file");
				}
				else if (sock)
					sock->DebugTrace("Loading private key '%s' -> %i\n", KeyFile, keyStatus);
			}

			if (!credentialsLoaded)
			{
				if (sock)
					sock->DebugTrace("%s:%i - Aborting SSL context setup: certificate/private key could not be loaded.\n", _FL);
				Library->SSL_CTX_free(Server);
				Server = nullptr;
				return nullptr;
			}
			
			status = Library->SSL_CTX_check_private_key(Server) == 1;
			if (!status)
				handleErr(_FL, "Private key does not match certificate");
			else if (sock)
				sock->DebugTrace("Private key check -> %i\n", status);
			
			// NOW configure TLS versions
			#if OPENSSL_VERSION_NUMBER >= 0x10100000L
				#ifndef TLS1_2_VERSION
					#define TLS1_2_VERSION 0x0303
				#endif
				Library->SSL_CTX_ctrl(Server, SSL_CTRL_SET_MIN_PROTO_VERSION, TLS1_2_VERSION, NULL);
				if (sock)
					sock->DebugTrace("Set minimum TLS version to 1.2\n");
			#endif

			// Configure TLS 1.3 ciphersuites (if supported) - optional, not critical
			#if OPENSSL_VERSION_NUMBER >= 0x10101000L
				// Try to set TLS 1.3 ciphers but don't fail if it's not available
				Library->SSL_CTX_set_ciphersuites(Server, "TLS_AES_256_GCM_SHA384:TLS_CHACHA20_POLY1305_SHA256:TLS_AES_128_GCM_SHA256");
			#endif

			// Configure TLS 1.2 and earlier ciphersuites.
			// Use a broad, compatible list that modern browsers accept.
			int result = Library->SSL_CTX_set_cipher_list(Server, "HIGH:!aNULL:!MD5:!3DES:!RC4:!EXPORT");
			if (sock)
				sock->DebugTrace("SSL_CTX_set_cipher_list('HIGH:!aNULL:!MD5:!3DES:!RC4:!EXPORT') -> %i\n", result);
			
			if (result != 1)
			{
				result = Library->SSL_CTX_set_cipher_list(Server, "DEFAULT");
				if (sock)
					sock->DebugTrace("SSL_CTX_set_cipher_list('DEFAULT') -> %i\n", result);
			}
			
			if (result != 1)
			{
				// If DEFAULT fails (very unlikely), try ALL
				result = Library->SSL_CTX_set_cipher_list(Server, "ALL");
				if (sock)
					sock->DebugTrace("SSL_CTX_set_cipher_list('ALL') -> %i\n", result);
			}
			
			if (result != 1)
			{
				// If still failing, try with reduced security level
				result = Library->SSL_CTX_set_cipher_list(Server, "DEFAULT:@SECLEVEL=0");
				if (sock)
					sock->DebugTrace("SSL_CTX_set_cipher_list('DEFAULT:@SECLEVEL=0') -> %i\n", result);
			}
			
			if (result != 1 && sock)
			{
				sock->DebugTrace("%s:%i - WARNING: Failed to set any cipher list! This will likely cause SSL_accept to fail.\n", _FL);
			}
			else if (sock)
			{
				sock->DebugTrace("Successfully configured ciphers\n");
			}

			if (!status && sock)
			{
				handleErr(_FL, "SSL context validation failed");
				Library->SSL_CTX_free(Server);
				Server = nullptr;
				return nullptr;
			}

			ServerCertFile = certFile;
			ServerKeyFile = keyFile;
		}
		
		return Server;
	}

	bool IsOk(SslSocket *sock)
	{
		bool Loaded =
			#ifdef WIN32
			LibSSL::IsLoaded() && LibEAY::IsLoaded();
			#else
			IsLoaded();
			#endif
		if (Loaded)
			return true;

		// Try and load again... cause the library can be provided by install on demand.
		#ifdef WIN32
		Loaded = LibSSL::Load(SSL_LIBRARY) &&
				 LibEAY::Load(EAY_LIBRARY);
		#else
		Loaded = Load(SSL_LIBRARY);
		#endif
		if (Loaded)
			InitLibrary(sock);
		return Loaded;
	}
};

static OpenSSL *Library = nullptr;

#if 0
#define SSL_DEBUG_LOCKING
#endif

void
SSL_locking_function(int mode, int n, const char *file, int line)
{
	LAssert(Library != NULL);
	if (Library)
	{
		if (!Library->Locks[n])
		{
			#ifdef SSL_DEBUG_LOCKING
			LgiTrace("SSL[%i] create\n", n);
			#endif
			Library->Locks[n] = new LMutex("SSL_locking_function");
		}

		#ifdef SSL_DEBUG_LOCKING
		LgiTrace("SSL[%i] lock=%i, unlock=%i, re=%i, wr=%i (mode=0x%x, cnt=%i, thr=0x%x, %s:%i)\n", n,
			TestFlag(mode, CRYPTO_LOCK),
			TestFlag(mode, CRYPTO_UNLOCK),
			TestFlag(mode, CRYPTO_READ),
			TestFlag(mode, CRYPTO_WRITE),
			mode,
			Library->Locks[n]->GetCount(),
			LCurrentThreadHnd(),
			file, line);
		#endif
		
		if (mode & CRYPTO_LOCK)
			Library->Locks[n]->Lock((char*)file, line);
		else if (mode & CRYPTO_UNLOCK)
			Library->Locks[n]->Unlock();
	}
}

unsigned long
SSL_id_function()
{
	return (unsigned long) LCurrentThreadId();
}

bool StartSSL(LString &ErrorMsg, SslSocket *sock)
{
	static LMutex Lock("StartSSL");
	
	#ifdef WINDOWS
	{ 	// Make sure we call WSAStartup without creating an LSocket.
		WSADATA WsaData;
		WSAStartup(MAKEWORD(2, 2), &WsaData);
	}
	#endif

	if (Lock.Lock(_FL))
	{
		if (!Library)
		{
			Library = new OpenSSL;
			if (Library && !Library->InitLibrary(sock))
			{
				ErrorMsg = Library->ErrorMsg;
				DeleteObj(Library);
			}
		}

		Lock.Unlock();
	}

	return Library != NULL;
}

void EndSSL()
{
	DeleteObj(Library);
}

struct SslSocketPriv : public LCancel
{
	LCapabilityClient *Caps = NULL;
	bool SslOnConnect = false;
	bool IsSSL = false;
	bool UseSSLrw = false;
	int Timeout = 20 * 1000;
	bool RawLFCheck = false;
	#ifdef _DEBUG
	bool LastWasCR = false;
	#endif
	bool IsBlocking = true;
	bool Banner = true;
	bool NoDisconnectEvent = false;
	LCancel *Cancel = NULL;
	SslSocket::TCertCallback certCallback;

	// Server:
	LString CertFile;
	LString KeyFile;
	OsSocket ListenSocket = INVALID_SOCKET;

	// This is for the connection logging.
	LString LogFile;
	bool LogFileError = false;
	LAutoPtr<LStream> LogStream;
	int LogFormat = 0;

	SslSocketPriv()
	{
		Cancel = this;
	}
};

SslSocket::SslSocket(LStream *logger, LCapabilityClient *caps, bool sslonconnect, bool RawLFCheck, bool banner) :
	Lock("SslSocket")
{
	d = new SslSocketPriv;
	log = logger;
	d->RawLFCheck = RawLFCheck;
	d->SslOnConnect = sslonconnect;
	d->Caps = caps;
	d->Banner = banner;
	
	LString ErrMsg;
	if (StartSSL(ErrMsg, this))
	{
		if (Library->IsOk(this) && banner)
		{
			char s[MAX_PATH_LEN];
			#ifdef WIN32
			char n[MAX_PATH_LEN];
			if (GetModuleFileNameA(Library->LibSSL::Handle(), n, sizeof(n)))
			{
				sprintf_s(s, sizeof(s), "Using '%s'", n);
				OnInformation(s);
			}
			if (GetModuleFileNameA(Library->LibEAY::Handle(), n, sizeof(n)))
			{
				sprintf_s(s, sizeof(s), "Using '%s'", n);
				OnInformation(s);
			}
			#else
			LString fp = Library->GetFullPath();
			if (fp)
			{
				sprintf_s(s, sizeof(s), "Using '%s'", fp.Get());
				OnInformation(s);
			}
			#endif
		}
	}
	else if (caps)
	{
		caps->NeedsCapability("openssl", ErrMsg);
	}
	else
	{
		OnError(0, "Can't load or find OpenSSL library.");
	}
}

SslSocket::~SslSocket()
{
	Close();
	if (ResumeSession && Library)
		Library->SSL_SESSION_free(ResumeSession);
	ResumeSession = nullptr;
	DeleteObj(d);
}

LStreamI *SslSocket::Clone()
{
	auto s = new SslSocket(log, d->Caps, true, false, false);
	if (s)
	{
		s->SetTimeout(GetTimeout());
		s->SetCertCallback(d->certCallback);
		s->UserRef = UserRef;
	}
	return s;
}

bool SslSocket::ResumeSessionFrom(SslSocket *control)
{
	if (!control || !control->Ssl || !Library)
		return false;

	auto session = Library->SSL_get1_session(control->Ssl);
	if (!session)
		return false;

	if (ResumeSession)
		Library->SSL_SESSION_free(ResumeSession);
	ResumeSession = session;
	return true;
}

LCancel *SslSocket::GetCancel()
{
	return d->Cancel;
}

void SslSocket::SetCancel(LCancel *c)
{
	d->Cancel = c;
}

int SslSocket::GetTimeout()
{
	return d->Timeout;
}

void SslSocket::SetTimeout(int ms)
{
	d->Timeout = ms;
}

void SslSocket::SetLog(LStream *logger)
{
	log = logger;
}

LStreamI *SslSocket::GetLog()
{
	return log;
}

void SslSocket::SetCertCallback(TCertCallback certCallback)
{
	d->certCallback = certCallback;
}

bool SslSocket::GetLocalIp(char *IpAddr)
{
	if (!IpAddr)
		return false;

	auto sock = Library->SSL_get_fd(Ssl);
	if (sock == INVALID_SOCKET)
		return false;

	struct sockaddr_in a;
	socklen_t addrlen = sizeof(a);
	if (getsockname(sock, (sockaddr*)&a, &addrlen))
		return false;

	auto ip = ntohl(a.sin_addr.s_addr);
	auto str = LIpToStr(ip);
	if (!str)
		return false;

	strcpy_s(IpAddr, 32, str);
	return true;
}

bool SslSocket::GetRemoteIp(char *IpAddr)
{
	if (!IpAddr)
		return false;

	auto sock = Library->SSL_get_fd(Ssl);
	if (sock == INVALID_SOCKET)
		return false;

	struct sockaddr_in a;
	socklen_t addrlen = sizeof(a);
	if (getpeername(sock, (sockaddr*)&a, &addrlen))
		return false;

	auto ip = ntohl(a.sin_addr.s_addr);
	auto str = LIpToStr(ip);
	if (!str)
		return false;

	strcpy_s(IpAddr, 32, str);
	return true;
}

void SslSocket::SetSslOnConnect(bool b)
{
	d->SslOnConnect = b;
}

LStream *SslSocket::GetLogStream()
{
	if (!d->LogStream && d->LogFile && !d->LogFileError)
	{
		if (!d->LogStream.Reset(new LFile))
			return NULL;
		
		if (!d->LogStream->Open(d->LogFile, O_WRITE))
		{
			d->LogStream.Reset();
			d->LogFileError = true; // Stop retrying the open and spamming the trace log.
			LgiTrace("%s:%i - Can't open '%s' for SSL logging.\n", _FL, d->LogFile.Get());
			return NULL;
		}
		
		// Seek to the end
		d->LogStream->SetPos(d->LogStream->GetSize());
	}
	
	return d->LogStream;
}

bool SslSocket::GetVariant(const char *Name, LVariant &Val, const char *Arr)
{
	if (!Stricmp(Name, "isSsl")) // Type: Bool
	{
		Val = true;
		return true;
	}
	else if (!Stricmp(Name, SslSocket_DebugLogging))
	{
		Val = DebugLogging;
		return true;
	}
	else if (!Stricmp(Name, SslSocket_LibInfo))
	{
		if (!Library)
			return false;
		#ifdef WINDOWS
		auto eay = Library->LibEAY::GetFullPath();
		#endif
		auto ssl = Library->LibSSL::GetFullPath();

		auto version = Library->SSLeay_version(SSLEAY_VERSION);
		if (!version)
			return false;

		LString s;
		s.Printf("%s\n"
			#ifdef WINDOWS
				"\t%s\n\t%s",
			#else
				"\t%s",
			#endif
			version,
			#ifdef WINDOWS
				eay.Get(),
			#endif
			ssl.Get());

		Val = s.Get();
		return true;
	}

	return false;
}

void SslSocket::Log(const char *Str, ssize_t Bytes, SocketMsgType Type)
{
	if (!ValidStr(Str))
		return;

	if (log)
		log->Write(Str, Bytes<0?(int)strlen(Str):Bytes, Type);
	else if (Type == SocketMsgError)
		LgiTrace("%.*s", Bytes, Str);
}

const char *SslSocket::GetErrorString()
{
	return ErrMsg;
}

void SslSocket::HandleError(const char *file, int line, const char *Msg)
{
	char *Part = strrchr((char*)file, DIR_CHAR);
	#ifndef WIN32
	printf("%s:%i - %s\n", file, line, Msg);
	#endif

	ErrMsg.Printf("Error: %s:%i - %s\n", Part ? Part + 1 : file, line, Msg);
	Log(ErrMsg, ErrMsg.Length(), SocketMsgError);
}

OsSocket SslSocket::GetRawSocket(BIO* bio)
{
	if (!bio)
		return INVALID_SOCKET;
	
	int socketFd = -1;
	// BIO_get_fd(b, c) expands to: BIO_ctrl(b, BIO_C_GET_FD, 0, (char *)c)
	auto result = Library->BIO_ctrl(bio, BIO_C_GET_FD, 0, &socketFd);
	return (result >= 0) ? OpenSslSocketHandle(socketFd) : INVALID_SOCKET;
};

OsSocket SslSocket::Handle(OsSocket Set)
{
	OsSocket h = INVALID_SOCKET;
	
	if (Set != INVALID_SOCKET)
	{
		long r;
		bool IsError = false;
		if (!Ssl)
		{
			Ssl = Library->SSL_new(Library->GetServer(this, NULL, NULL));
		}
		if (Ssl)
		{
			r = Library->SSL_set_fd(Ssl, (int) Set);
			Bio = Library->SSL_get_rbio(Ssl);
			Library->SSL_set_accept_state(Ssl);
			r = Library->SSL_accept(Ssl);
			if (r <= 0)
				IsError = true;
			else if (r == 1)
				h = Set;
		}
		else IsError = true;

		if (IsError)
		{
			long e = Library->ERR_get_error();
			char *Msg = Library->ERR_error_string(e, 0);
			Log(Msg, -1, SocketMsgError);
			return INVALID_SOCKET;
		}
	}
	else if (d->ListenSocket != INVALID_SOCKET)
	{
		h = d->ListenSocket;
	}
	else if (Bio)
	{
		h = GetRawSocket(Bio);
	}
	
	return h;
}

bool SslSocket::IsOpen()
{
	return Bio != 0 && !d->Cancel->IsCancelled();
}

LString SslSocket::GetSslErr()
{
	LString s;

	if (auto bio = Library->BIO_new(Library->BIO_s_mem()))
	{
		Library->ERR_print_errors(bio);	
		char *buf = NULL;
		size_t len = Library->BIO_get_mem_data(bio, &buf);
		s.Set(buf, len);
		Library->BIO_free(bio);
	}

	return s;
}

int SslSocket::Open(const char *HostAddr, int Port)
{
	bool Status = false;
	// auto startTs = LCurrentTime();
	LMutex::Auto Lck(&Lock, _FL);

DebugTrace("%s:%i - SslSocket::Open(%s,%i)\n", _FL, HostAddr, Port);
	
	if (Library &&
		Library->IsOk(this) &&
		HostAddr)
	{
		char h[256];
		sprintf_s(h, sizeof(h), "%s:%i", HostAddr, Port);

		// Do SSL handshake?
		if (d->SslOnConnect)
		{
			// SSL connection..
			d->IsSSL = true;
			if (Library->Client)
			{
				Bio = Library->BIO_new_ssl_connect(Library->Client);
DebugTrace("%s:%i - BIO_new_ssl_connect=%p\n", _FL, Bio);
				if (Bio)
				{
					Library->BIO_get_ssl(Bio, &Ssl);
DebugTrace("%s:%i - BIO_get_ssl=%p\n", _FL, Ssl);
					if (Ssl)
					{
						if (ResumeSession)
							Library->SSL_set_session(Ssl, ResumeSession);

						const int verifyDataIndex = Library->VerifyDataIndex;
						struct VerifyDetails
						{
							SSL *ssl;
							int index;
							SslSocket *sock = NULL;
							long error = X509_V_OK;
							int depth = -1;
							LString subject, issuer;

							VerifyDetails(SSL *connection, int dataIndex) : ssl(connection), index(dataIndex) {}
							~VerifyDetails()
							{
								Library->SSL_set_verify(ssl, SSL_VERIFY_NONE, NULL);
								if (index >= 0)
									Library->SSL_set_ex_data(ssl, index, NULL);
							}
						} verifyDetails(Ssl, verifyDataIndex);
						if (verifyDataIndex >= 0 && Library->SSL_set_ex_data(Ssl, verifyDataIndex, &verifyDetails))
						{
							verifyDetails.sock = this;
							Library->SSL_set_verify(Ssl, SSL_VERIFY_NONE, [](int preverifyOk, X509_STORE_CTX *ctx) -> int
							{
								auto ssl = (SSL*)Library->X509_STORE_CTX_get_ex_data(ctx,
									Library->SSL_get_ex_data_X509_STORE_CTX_idx());
								auto details = ssl ? (VerifyDetails*)Library->SSL_get_ex_data(ssl, Library->VerifyDataIndex) : NULL;
								char subject[1024] = "";
								char issuer[1024] = "";
								if (auto cert = Library->X509_STORE_CTX_get_current_cert(ctx))
								{
									Library->X509_NAME_oneline(Library->X509_get_subject_name(cert), subject, sizeof(subject));
									Library->X509_NAME_oneline(Library->X509_get_issuer_name(cert), issuer, sizeof(issuer));
								}
								int err = Library->X509_STORE_CTX_get_error(ctx);
								int depth = Library->X509_STORE_CTX_get_error_depth(ctx);
								const char *errStr = Library->X509_verify_cert_error_string(err);
								if (details && details->sock)
									details->sock->DebugTrace("verify chain: depth=%i ok=%i error=%i(%s) cert='%s' issuer='%s'\n",
										depth, preverifyOk, err, errStr ? errStr : "unknown", subject, issuer);
								if (!preverifyOk && details)
								{
									details->error = err;
									details->depth = depth;
									details->subject = subject;
									details->issuer = issuer;
								}
								return preverifyOk;
							});
						}
						else
							Library->SSL_set_verify(Ssl, SSL_VERIFY_NONE, NULL);
						char tlsHost[256] = "";
						NormalizeTlsHost(HostAddr, tlsHost, sizeof(tlsHost));
						const char *verifyHost = tlsHost[0] ? tlsHost : HostAddr;

						// SNI setup
						Library->SSL_set_tlsext_host_name(Ssl, verifyHost);
						if (!Library->SSL_set1_host(Ssl, verifyHost))
						{
							HandleError(_FL, "SSL_set1_host failed.");
						}
						else
						{
							// Library->SSL_CTX_set_timeout()
							Library->BIO_set_conn_hostname(Bio, HostAddr);
							#if OPENSSL_VERSION_NUMBER < 0x10100000L
								Library->BIO_set_conn_int_port(Bio, &Port);
							#else
								LString sPort;
								sPort.Printf("%i", Port);
								Library->BIO_set_conn_port(Bio, sPort.Get());
							#endif

							// Do non-block connect
							uint64 Start = LCurrentTime();
							int To = GetTimeout();
							
							IsBlocking(false);
							
							const int SLEEP_MS = 50;
							int r;
							#ifdef MAC
							{
								LMutex::Auto lck(Library, _FL);
								r = Library->SSL_connect(Ssl);
							}
							#else
							r = Library->SSL_connect(Ssl);
							#endif
							int err = 0;
							// SSL_ERROR_WANT_CONNECT represents the asynchronous TCP connect,
							// rather than a TLS protocol error. Retain its OS error separately
							// because OpenSSL's error queue is normally empty in that case.
							int tcpConnectError = 0;
DebugTrace("%s:%i - initial SSL_connect=%i, err=%i\n", _FL, r, Library->SSL_get_error(Ssl, r));
							while (r != 1 && !d->Cancel->IsCancelled())
							{
								err = Library->SSL_get_error(Ssl, r);
DebugTrace("%s:%i - SSL_get_error=%i\n", _FL, err);

								if (err == SSL_ERROR_WANT_CONNECT)
								{
									// This MUST wait until the OS reports this file descriptor is WRITABLE
									// before it can call SSL_connect again. Bio is an SSL filter BIO here;
									// BIO_C_GET_FD on that outer filter does not reliably return its
									// underlying socket on Windows. SSL_get_fd resolves the transport BIO.
									int socketFd = Library->SSL_get_fd(Ssl);
									auto fd = OpenSslSocketHandle(socketFd);
									int result = -1;
									if (!ValidSocket(fd))
									{
										DebugTrace("%s:%i - SSL_ERROR_WANT_CONNECT but BIO has no valid socket.\n", _FL);
										break;
									}

DebugTrace("%s:%i - starting SSL_ERROR_WANT_CONNECT loop, fd=" LPrintfSock "\n", _FL, fd);
									while (!d->Cancel->IsCancelled() && HasntTimedOut())
									{
										#if defined(_WIN32)
											fd_set write_fds;
											FD_ZERO(&write_fds);
											FD_SET(fd, &write_fds);
											timeval tv = { 0, SLEEP_MS*1000 };
											result = select(0, NULL, &write_fds, NULL, &tv);
										#else
											struct pollfd pfd;
											pfd.fd = fd;
											pfd.events = POLLOUT; // Wait for write capability
											result = poll(&pfd, 1, SLEEP_MS);
										#endif
										if (result < 0)
										{
											tcpConnectError = SystemErrorCode;
											DebugTrace("%s:%i - TCP connect wait failed, error=%i.\n", _FL, tcpConnectError);
											break;
										}
										if (result == 0)
											continue;

										// A writable socket may mean either that connect succeeded or that
										// it failed. SO_ERROR provides the definitive result on both cases.
										socklen_t errorLength = sizeof(tcpConnectError);
										if (getsockopt(fd, SOL_SOCKET, SO_ERROR, (char*)&tcpConnectError, &errorLength) != 0)
										{
											tcpConnectError = SystemErrorCode;
											DebugTrace("%s:%i - getsockopt(SO_ERROR) failed, error=%i.\n", _FL, tcpConnectError);
										}
										else
										{
											DebugTrace("%s:%i - TCP connect wait completed, SO_ERROR=%i.\n", _FL, tcpConnectError);
										}
										break;
									}
DebugTrace("%s:%i - result=%i, cancel=%i\n", _FL, result, d->Cancel->IsCancelled());
									if (result < 0 || tcpConnectError != 0 || d->Cancel->IsCancelled() || !HasntTimedOut())
										break; // error or cancelled
									// success: continue on to call SSL_connect again.
								}
								// Break immediately on fatal errors; only WANT_* codes are retryable
								else if (err != SSL_ERROR_WANT_READ &&
									err != SSL_ERROR_WANT_WRITE &&
									err != SSL_ERROR_WANT_X509_LOOKUP &&
									err != SSL_ERROR_WANT_RETRY_VERIFY)
									break;

								LSleep(SLEEP_MS);

								try
								{
									#ifdef MAC
										// OpenSSL on mac seems to not be thread safe... at least for this
										// call. Really guys? Really?
										LMutex::Auto lck(Library, _FL);
									#endif
									auto startTs = LCurrentTime();
DebugTrace("%s:%i - calling SSL_connect...\n", _FL);
									r = Library->SSL_connect(Ssl);
DebugTrace("%s:%i - SSL_connect=%i\n", _FL, r);
									auto elapsedTs = LCurrentTime() - startTs;
									if (elapsedTs > 200)
									{
										LgiTrace("%s:%i Error: SSL_connect blocked when it shouldn't! (%ims)\n", _FL, (int)elapsedTs);
									}
								}
								catch (...)
								{
									r = -1;
									LgiTrace("%s:%i - SSL_connect crashed.\n", _FL);
								}

DebugTrace("%s:%i - SSL_connect=%i (%i of %i ms)\n", _FL, r, (int)(LCurrentTime() - Start), (int)To);

								bool TimeOut = !HasntTimedOut();
								if (TimeOut)
								{
DebugTrace("%s:%i - SSL connect timeout, to=%i\n", _FL, To);
									HandleError(_FL, "Connection timeout.");
									break;
								}
							}
DebugTrace("%s:%i - open loop finished, r=%i, Cancelled=%i\n", _FL, r, d->Cancel->IsCancelled());

							auto getCert = [&]() -> TCertData
								{
									TCertData id;

									// Get certificate fingerprint
									if (auto cert = Library->SSL_get_peer_certificate(Ssl))
									{
										unsigned char md[64];
										unsigned int mdLen = 0;
										if (Library->X509_digest(cert, Library->EVP_sha256(), md, &mdLen) && mdLen > 0)
											id.Add(md, mdLen);
										Library->X509_free(cert);
									}

									return id;
								};

							auto getVerifyMessage = [&](long verify) -> LString
								{
									auto msg = Library->X509_verify_cert_error_string(verify);
									bool captured = verifyDetails.error == verify && verifyDetails.depth >= 0;
									auto depth = captured ? LString::Fmt("%i", verifyDetails.depth) : LString("unavailable");
									return LString::Fmt("%s (verify=%li, depth=%s, subject='%s', issuer='%s')",
										msg ? msg : "unknown certificate verification error", verify, depth.Get(),
										captured && verifyDetails.subject ? verifyDetails.subject.Get() : "unavailable",
										captured && verifyDetails.issuer ? verifyDetails.issuer.Get() : "unavailable");
								};

							auto getCertJson = [&](long verify) -> LString
								{
									LJson j;
									j.Set(JSON_HOST, HostAddr);
									auto msg = getVerifyMessage(verify);
									j.Set(JSON_MESSAGE, msg);

									auto certId = getCert();
									if (certId.Length())
									{
										auto certIdHex = LHex(LString((const char*)certId.AddressOf(), certId.Length()));
										j.Set(JSON_CERT, certIdHex);
									}									
									if (UserRef)
										j.Set(JSON_REF, UserRef);

									return j.GetJson();
								};

							if (r == 1)
							{
								long verify = Library->SSL_get_verify_result(Ssl);
								if (verify != X509_V_OK)
								{
									// Check if the app has stored an override for this certificate
									if (d->certCallback)
									{
										auto certId = getCert();
										if (certId.Length() &&
											d->certCallback(HostAddr, &certId))
										{
											// Override the cert issue and connect anyway...
											goto HandleConnect;
										}
									}

									#ifdef WINDOWS
									// CryptoAPI can complete partial chains by downloading missing
									// intermediates from AIA URLs, which OpenSSL can't. If the retry
									// verifies, accept it and connect.
									if (verify == X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT ||
										verify == X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT_LOCALLY)
									{
										if (auto cert = Library->SSL_get_peer_certificate(Ssl))
										{
											long retried = Library->VerifyChainWithAia(cert);
											Library->X509_free(cert);
											if (retried == X509_V_OK)
											{
												DebugTrace("verify: chain completed via AIA, accepted\n");
												goto HandleConnect;
											}
											DebugTrace("verify: AIA chain retry failed: %s\n", getVerifyMessage(retried).Get());
										}
									}
									#endif

									if (d->Caps)
									{
										DebugTrace("TLS peer verify failed: %s\n", getVerifyMessage(verify).Get());
										d->Caps->NeedsCapability(CAPS_CERT_ERROR, getCertJson(verify));
									}
									else
									{
										auto msg = getVerifyMessage(verify);
										HandleError(_FL, LString::Fmt(
											"TLS peer verify failed: %s (verifyHost='%s', connectHost='%s')",
											msg.Get(),
											verifyHost ? verifyHost : "",
											HostAddr ? HostAddr : "")
											.Get());
									}
								}
								else
								{
								HandleConnect:
									IsBlocking(true);
									Library->SSL_set_mode(Ssl, SSL_MODE_AUTO_RETRY);
									Status = true;
									
									if (d->Banner)
									{
										char m[256];
										sprintf_s(m, sizeof(m), "Connected to '%.220s' using SSL", h);
										OnInformation(m);
									}
								}
							}
							else if (!d->Cancel->IsCancelled())
							{
								long verify = Library->SSL_get_verify_result(Ssl);
								if (verify != X509_V_OK)
									DebugTrace("handshake failed with verify error: %s\n", getVerifyMessage(verify).Get());
								if (verify != X509_V_OK && d->Caps)
								{
									d->Caps->NeedsCapability(CAPS_CERT_ERROR,
										getCertJson(verify));
								}
								else
								{
									// Get the classification for the final SSL_connect call; err may
									// otherwise describe a prior retry attempt.
									err = Library->SSL_get_error(Ssl, r);
									auto sslErr = GetSslErr().Strip();
									LString errMsg;
									if (tcpConnectError != 0)
									{
										LError systemError(tcpConnectError);
										errMsg.Printf("SSL_connect(%s:%i) failed before TLS handshake: "
											"SSL_get_error=%i, socket error=%i (%s)",
											HostAddr, Port, err, tcpConnectError, systemError.GetMsg().Get());
									}
									else if (sslErr)
									{
										errMsg.Printf("SSL_connect(%s:%i) failed: SSL_get_error=%i, %s",
											HostAddr, Port, err, sslErr.Get());
									}
									else
									{
										errMsg.Printf("SSL_connect(%s:%i) failed: SSL_get_error=%i "
											"(OpenSSL error queue was empty)", HostAddr, Port, err);
									}
									HandleError(_FL, errMsg);
								}
							}
						}
					}
					else HandleError(_FL, "BIO_get_ssl failed.");
				}
				else HandleError(_FL, "BIO_new_ssl_connect failed.");
			}
			else HandleError(_FL, "No Ctx.");
		}
		else
		{
			Bio = Library->BIO_new_connect(h);
DebugTrace("%s:%i - BIO_new_connect=%p\n", _FL, Bio);
			if (Bio)
			{
				// Non SSL... go into non-blocking mode so that if ::Close() is called we
				// can quit out of the connect loop.
				IsBlocking(false);

				uint64 Start = LCurrentTime();
				int To = GetTimeout();

				long r = Library->BIO_do_connect(Bio);
DebugTrace("%s:%i - BIO_do_connect=%i\n", _FL, r);
				while (r != 1 && !d->Cancel->IsCancelled())
				{
					if (!Library->BIO_should_retry(Bio))
					{
						break;
					}

					LSleep(50);
					r = Library->BIO_do_connect(Bio);
DebugTrace("%s:%i - BIO_do_connect=%i\n", _FL, r);

					if (!HasntTimedOut())
					{
DebugTrace("%s:%i - open timeout, to=%i\n", _FL, To);
						OnError(0, "Connection timeout.");
						break;
					}
				}

DebugTrace("%s:%i - open loop finished=%i\n", _FL, r);

				if (r == 1)
				{
					IsBlocking(true);
					Status = true;

					char m[256];
					sprintf_s(m, sizeof(m), "Connected to '%.220s'", h);
					OnInformation(m);
				}
				else
					HandleError(_FL, "BIO_do_connect failed");
			}
			else HandleError(_FL, "BIO_new_connect failed");
		}
	}
	
	if (!Status)
	{
		// A failed connect isn't a disconnect.
		d->NoDisconnectEvent = true;
		Close();
		d->NoDisconnectEvent = false;
	}

DebugTrace("%s:%i - SslSocket::Open status=%i\n", _FL, Status);
 
	return Status;
}

bool SslSocket::SetVariant(const char *Name, LVariant &Value, const char *Arr)
{
	bool Status = false;

	if (!Library || !Name)
		return false;

	if (!_stricmp(Name, SslSocket_LogFile))
	{
		d->LogFile = Value.Str();
		Status = true;
	}
	else if (!_stricmp(Name, SslSocket_LogFormat))
	{
		d->LogFormat = Value.CastInt32();
		Status = true;
	}
	else if (!Stricmp(Name, SslSocket_DebugLogging))
	{
		DebugLogging = Value.CastInt32() != 0;
		Status = true;
	}
	else if (!Stricmp(Name, SslSocket_CertFile))
	{
		d->CertFile = Value.Str();
		Status = true;
	}
	else if (!Stricmp(Name, SslSocket_SslOnConnect))
	{
		SetSslOnConnect(Value.CastInt32());
		Status = true;
	}
	else if (!Stricmp(Name, SslSocket_KeyFile))
	{
		d->KeyFile = Value.Str();
		Status = true;
	}	
	else if (!Stricmp(Name, LSocket_Protocol))
	{
		char *v = Value.CastString();
		
		if (v && stristr(v, "SSL"))
		{
			if (!Bio)
			{
				d->SslOnConnect = true;
			}
			else
			{
				if (!Library->Client)
				{
					HandleError(_FL, "Library->Client is null.");
				}
				else
				{
					Ssl = Library->SSL_new(Library->Client);
DebugTrace("%s:%i - SSL_new=%p\n", _FL, Ssl);
					if (!Ssl)
					{
						HandleError(_FL, "SSL_new failed.");
					}
					else
					{
						int r = Library->SSL_set_bio(Ssl, Bio, Bio);
DebugTrace("%s:%i - SSL_set_bio=%i\n", _FL, r);
		
						uint64 Start = LCurrentTime();
						int To = GetTimeout();
						while (HasntTimedOut())
						{
							#ifdef MAC
							{
								LMutex::Auto lck(Library, _FL);
								r = Library->SSL_connect(Ssl);
							}
							#else
							r = Library->SSL_connect(Ssl);
							#endif
DebugTrace("%s:%i - SSL_connect=%i\n", _FL, r);
							if (r < 0)
								LSleep(100);
							else
								break;
						}

						if (r > 0)
						{
							Status = d->UseSSLrw = d->IsSSL = true;
							OnInformation("Session is now using SSL");

							X509 *ServerCert = Library->SSL_get_peer_certificate(Ssl);
DebugTrace("%s:%i - SSL_get_peer_certificate=%p\n", _FL, ServerCert);
							if (ServerCert)
							{
								char Txt[256] = "";
								Library->X509_NAME_oneline(	Library->X509_get_subject_name(ServerCert),
															Txt, sizeof(Txt));
DebugTrace("%s:%i - X509_NAME_oneline=%s\n", _FL, Txt);
								OnInformation(Txt);
							}

							// SSL_get_verify_result
						}
						else
						{
							HandleError(_FL, "SSL_connect failed.");

							r = Library->SSL_get_error(Ssl, r);
							char *Msg = Library->ERR_error_string(r, 0);
							if (Msg)
							{
								OnError(r, Msg);
							}
						}
					}
				}
			}
		}
	}

	return Status;
}

int SslSocket::Close()
{
	bool Prev = d->Cancel->IsCancelled();
	d->Cancel->Cancel();
	LMutex::Auto Lck(&Lock, _FL);

	if (!Library)
	{
		LgiTrace("%s:%i - Error: no library.\n", _FL);
		return false;
	}

	bool WasConnected = Ssl != nullptr || Bio != nullptr;
	OsSocket socket = GetRawSocket(Bio);

	if (Ssl)
	{
		Library->SSL_shutdown(Ssl);
		Library->SSL_free(Ssl);
		Ssl = nullptr;
		Bio = nullptr;
	}
	else if (Bio)
	{
		Library->BIO_free_all(Bio);
		Bio = nullptr;
	}	

	if (socket != INVALID_SOCKET && socket != d->ListenSocket)
	{
		// Closing while input is unread or still arriving (e.g. TLS 1.3 session tickets)
		// sends RST, which can discard data the peer has not yet read. Half-close and wait
		// briefly for the peer's EOF instead, unless the caller cancelled the connection.
		if (WasConnected && !Prev)
		{
			const int maxWaitMs = 1500;
			int waitMs = d->Timeout > 0 ? MIN(d->Timeout, maxWaitMs) : maxWaitMs;
			auto deadline = LCurrentTime() + waitMs;
			char unread[4096];

			#if defined WIN32
				shutdown(socket, SD_SEND);
			#else
				shutdown(socket, SHUT_WR);
			#endif
			for (;;)
			{
				auto now = LCurrentTime();
				if (now >= deadline)
					break;

				fd_set readable;
				FD_ZERO(&readable);
				FD_SET(socket, &readable);
				auto remaining = deadline - now;
				timeval tv{};
				tv.tv_sec = static_cast<decltype(tv.tv_sec)>(remaining / 1000);
				tv.tv_usec = static_cast<decltype(tv.tv_usec)>((remaining % 1000) * 1000);
				auto ready = select((int)socket + 1, &readable, nullptr, nullptr, &tv);
				if (ready < 0 && errno == EINTR)
					continue;
				if (ready <= 0 || recv(socket, unread, sizeof(unread), 0) <= 0)
					break;
			}
		}

		#if defined WIN32
			closesocket(socket);
		#else
			close(socket);
		#endif
	}

	if (d->ListenSocket != INVALID_SOCKET)
	{
		LgiTrace("Closing d->ListenSocket=%i\n", d->ListenSocket);
		#if defined WIN32
			closesocket(d->ListenSocket);
		#else
			close(d->ListenSocket);
		#endif
		d->ListenSocket = INVALID_SOCKET;
	}

	d->Cancel->Cancel(Prev);

	if (WasConnected && !d->NoDisconnectEvent)
		OnDisconnect();

	return true;
}

bool SslSocket::SetCert(LString certFile, LString keyFile)
{
	d->CertFile = certFile;
	d->KeyFile = keyFile;

	// Check if the files are readable.
	auto cert = LReadFile(d->CertFile);
	if (!cert)
	{
		LgiTrace("%s:%i - Unable to read certificate file '%s'\n", _FL, d->CertFile.Get());
		return false;
	}

	auto key = LReadFile(d->KeyFile);
	if (!key)
	{
		LgiTrace("%s:%i - Unable to read private key file '%s'\n", _FL, d->KeyFile.Get());
		return false;
	}

	return true;
}

bool SslSocket::Listen(int Port)
{
	if (!Library)
	{
		LgiTrace("%s:%i - No library\n", _FL);
		return false;
	}
	
	if (d->ListenSocket != INVALID_SOCKET)
		Close();

	auto ctx = Library->GetServer(this, d->CertFile, d->KeyFile);
	if (!ctx)
	{
		LgiTrace("%s:%i - Failed to create SSL server context.\n", _FL);
		return false;
	}
	
	struct sockaddr_in addr;
	addr.sin_family = AF_INET;
	addr.sin_port = htons(Port);
	addr.sin_addr.s_addr = htonl(INADDR_ANY);

	d->ListenSocket = socket(AF_INET, SOCK_STREAM, 0);
	if (d->ListenSocket < 0)
	{
		LgiTrace("%s:%i - socket failed\n", _FL);

		LError err(SystemErrorCode);
		OnError(err.GetCode(), err.GetMsg());
		return false;
	}

	int reuse = 1;
	if (setsockopt(d->ListenSocket, SOL_SOCKET, SO_REUSEADDR,
				   (const char*)&reuse, sizeof(reuse)) < 0)
	{
		LError err(SystemErrorCode);
		OnError(err.GetCode(), err.GetMsg());
		Close();
		return false;
	}

	if (bind(d->ListenSocket, (struct sockaddr*)&addr, sizeof(addr)) < 0)
	{
		LError err(SystemErrorCode);
		OnError(err.GetCode(), err.GetMsg());

		LgiTrace("%s:%i - bind failed %i, %s\n", _FL, err.GetCode(), err.GetMsg().Get());
		Close();
		return false;
	}

	if (listen(d->ListenSocket, 1) < 0)
	{
		LgiTrace("%s:%i - listen failed\n", _FL);

		LError err(SystemErrorCode);
		OnError(err.GetCode(), err.GetMsg());
		Close();
		return false;
	}	

	LgiTrace("%s:%i - listen(%i) ok\n", _FL, Port);
	return true;
}

bool SslSocket::CanAccept(int TimeoutMs)
{
	return IsReadable(TimeoutMs);
}

bool SslSocket::Accept(LSocketI *sock)
{
	auto sslSock = dynamic_cast<SslSocket*>(sock);
	if (!sslSock)
	{
		OnError(0, "No sock param.");
		return false;
	}
	
	if (!d->ListenSocket)
	{
		OnError(0, "Not listening.");
		return false;
	}

	auto ctx = Library->GetServer(this, d->CertFile, d->KeyFile);
	if (!ctx)
	{
		LgiTrace("%s:%i - Failed to create SSL server context.\n", _FL);
		OnError(0, "GetServer failed");
		return false;
	}

	struct sockaddr_in addr;
	socklen_t len = sizeof(addr);
	OsSocket client = accept(d->ListenSocket, (struct sockaddr*)&addr, &len);
	if (client < 0)
	{
		OnError(0, "Unable to accept");
		return false;
	}
	
	sslSock->Ssl = Library->SSL_new(ctx);
	if (!sslSock->Ssl)
	{
		OnError(0, "SSL_new failed.");
		goto OnError;
	}
	
	if (!Library->SSL_set_fd(sslSock->Ssl, (int)client))
	{
		OnError(0, "SSL_set_fd failed.");
		goto OnError;
	}

	Library->SSL_set_accept_state(sslSock->Ssl);

	// Enable automatic retry mode for handshake
	Library->SSL_ctrl(sslSock->Ssl, SSL_CTRL_SET_READ_AHEAD, 1, NULL);

	if (d->SslOnConnect)
	{
		if (!SetSocketBlockingMode(client, false))
		{
			OnError(SystemErrorCode, "Failed to set accepted socket non-blocking mode.");
			goto OnError;
		}

		auto start = LCurrentTime();
		auto timeoutMs = sslSock->GetTimeout();
		auto result = -1;
		auto code = 0;
		LString details;
		bool handshakeOk = false;

		while (!sslSock->d->Cancel->IsCancelled())
		{
			result = Library->SSL_accept(sslSock->Ssl);
			if (result == 1)
			{
				handshakeOk = true;
				break;
			}

			code = Library->SSL_get_error(sslSock->Ssl, result);
			if (code != SSL_ERROR_WANT_READ &&
				code != SSL_ERROR_WANT_WRITE &&
				code != SSL_ERROR_WANT_CONNECT &&
				code != SSL_ERROR_WANT_X509_LOOKUP &&
				code != SSL_ERROR_WANT_RETRY_VERIFY)
			{
				break;
			}

			if (timeoutMs >= 0)
			{
				auto elapsed = LCurrentTime() - start;
				if (elapsed >= timeoutMs)
				{
					code = SSL_ERROR_SYSCALL;
					details = "TLS handshake timeout.";
					break;
				}
			}

			fd_set set;
			FD_ZERO(&set);
			FD_SET(client, &set);

			int waitMs = 50;
			if (timeoutMs >= 0)
			{
				auto elapsed = LCurrentTime() - start;
				int remaining = elapsed >= static_cast<uint64_t>(timeoutMs) ?
					1 : timeoutMs - static_cast<int>(elapsed);
				waitMs = MIN(waitMs, remaining);
			}

			struct timeval tv = {waitMs / 1000, (waitMs % 1000) * 1000};
			int sel = 0;
			if (code == SSL_ERROR_WANT_WRITE)
				sel = select((int)client + 1, NULL, &set, NULL, &tv);
			else
				sel = select((int)client + 1, &set, NULL, NULL, &tv);

			if (sel < 0)
			{
				code = SSL_ERROR_SYSCALL;
				break;
			}
		}

		SetSocketBlockingMode(client, true);

		if (!handshakeOk)
		{
			if (!details && (code == SSL_ERROR_SSL || code == SSL_ERROR_SYSCALL))
				details = GetSslErr().Strip();

			if (!details)
				details.Printf("SSL_get_error=%i", code);

			OnError(code, LString::Fmt("SSL_accept failed (result=%i): %s", result, details.Get()));
			goto OnError;
		}
	}
	
	sslSock->Bio = Library->SSL_get_rbio(sslSock->Ssl);
	if (!sslSock->Bio)
	{
		OnError(0, "SSL_get_rbio failed.");
		goto OnError;
	}

	sslSock->d->UseSSLrw = true;
	return true;

OnError:
	if (sslSock->Ssl)
	{
		Library->SSL_free(sslSock->Ssl);
		sslSock->Ssl = nullptr;
		sslSock->Bio = nullptr;
	}

	if (client != INVALID_SOCKET)
	{
		#if defined WIN32
			closesocket(client);
		#else
			close(client);
		#endif
	}

	sslSock->d->UseSSLrw = false;
	return false;
}

bool SslSocket::IsBlocking()
{
	return d->IsBlocking;
}

#if defined(_WIN32)
#include <winsock2.h>
#else
#include <fcntl.h>
#endif

#if defined(_WIN32)
#include <winsock2.h>
#else
#include <fcntl.h>
#endif

// Define the internal OpenSSL command macro for getting a file descriptor
#ifndef BIO_C_GET_FD
#define BIO_C_GET_FD 105
#endif

void SslSocket::IsBlocking(bool block)
{
	d->IsBlocking = block;

	// Helper lambda to change OS-level socket flags
	auto applySocketNbio = [this, block](OsSocket socket_fd) {
		if (!ValidSocket(socket_fd)) return;
		
#if defined(_WIN32)
		u_long mode = block ? 0 : 1;
		ioctlsocket(socket_fd, FIONBIO, &mode);
#else
		int flags = fcntl(socket_fd, F_GETFL, 0);
		if (flags != -1) {
			if (block) {
				fcntl(socket_fd, F_SETFL, flags & ~O_NONBLOCK);
			} else {
				fcntl(socket_fd, F_SETFL, flags | O_NONBLOCK);
			}
		}
#endif
	};

	if (Ssl)
	{
		// 1. Configure OpenSSL internal non-blocking mode flags
		if (!block)
			// These symbols are exportable functions, check if they are bound in your Library wrapper
			Library->SSL_set_mode(Ssl, SSL_MODE_ENABLE_PARTIAL_WRITE | SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER);

		// 2. Fetch the read and write BIOs
		auto rbio = Library->SSL_get_rbio(Ssl);
		auto wbio = Library->SSL_get_wbio(Ssl);

		if (rbio) Library->BIO_set_nbio(rbio, !block);
		if (wbio && wbio != rbio) Library->BIO_set_nbio(wbio, !block);

		// 3. Extract the file descriptor safely using raw BIO_ctrl and update OS state
		auto fd = GetRawSocket(rbio);
		if (!ValidSocket(fd))
			fd = GetRawSocket(wbio);
		
		if (ValidSocket(fd))
			applySocketNbio(fd);

		DebugTrace("Ssl object updated: IsBlocking(%i), FD=" LPrintfSock "\n", block, fd);
	}
	else if (Bio)
	{
		// 1. Set the BIO layer non-blocking flag
		long r = Library->BIO_set_nbio(Bio, !d->IsBlocking);
		
		// 2. Extract the file descriptor safely using raw BIO_ctrl and update OS state
		auto fd = GetRawSocket(Bio);
		if (ValidSocket(fd)) {
			applySocketNbio(fd);
		}

		DebugTrace("BIO_set_nbio(%i)=%li, FD=" LPrintfSock "\n", block, r, fd);
	}
	else DebugTrace("IsBlocking(%i) with no Bio or Ssl.\n", block);
}

bool SslSocket::IsReadable(int TimeoutMs)
{
	if (Ssl)
	{
		if (!Library)
		{
			LgiTrace("%s:%i - No library\n", _FL);
			return false;
		}

		if (Library->SSL_has_pending(Ssl) || Library->SSL_pending(Ssl) > 0)
		{
			// LgiTrace("%s:%i - No pending\n", _FL);
			return true;
		}
	}

	// Assign to local var to avoid a thread changing it
	// on us between the validity check and the select.
	// Which is important because a socket value of -1
	// (ie invalid) will crash the FD_SET macro.
	auto s = Handle();
	if (!ValidSocket(s))
	{
		LgiTrace("%s:%i - Not a valid socket.\n", _FL);
	}
	else if (!d->Cancel->IsCancelled())
	{
		struct timeval t = {TimeoutMs / 1000, (TimeoutMs % 1000) * 1000};

		fd_set r;
		FD_ZERO(&r);
		FD_SET(s, &r);
		
		int v = select((int)s+1, &r, 0, 0, &t);
		if (v > 0 && FD_ISSET(s, &r))
		{
			return true;
		}
		else if (v < 0)
		{
			#if 0 && WINDOWS
			int error = SystemErrorCode;
			LError systemError(error);
			LgiTrace("%s:%i - select failed for socket=" LPrintfSock ": %i (%s)\n",
				_FL, s, error, systemError.GetMsg().Get());
			#endif
			// Error();
		}
	}

	return false;
}

bool SslSocket::IsWritable(int TimeoutMs)
{
	// Assign to local var to avoid a thread changing it
	// on us between the validity check and the select.
	// Which is important because a socket value of -1
	// (ie invalid) will crash the FD_SET macro.
	OsSocket s = Handle();
	if (!d->Cancel->IsCancelled() && ValidSocket(s))
	{
		struct timeval t = {TimeoutMs / 1000, (TimeoutMs % 1000) * 1000};

		fd_set w;
		FD_ZERO(&w);
		FD_SET(s, &w);
		
		int v = select((int)s+1, &w, 0, 0, &t);
		if (v > 0 && FD_ISSET(s, &w))
		{
			return true;
		}
		else if (v < 0)
		{
			// Error();
		}
	}
	else LgiTrace("%s:%i - Not a valid socket.\n", _FL);

	return false;
}

void SslSocket::OnWrite(const char *Data, ssize_t Len)
{
	#ifdef _DEBUG
	if (d->RawLFCheck)
	{
		const char *End = Data + Len;
		while (Data < End)
		{
			LAssert(*Data != '\n' || d->LastWasCR);
			d->LastWasCR = *Data == '\r';
			Data++;
		}
	}
	#endif
	
	// Log(Data, Len, SocketMsgSend);
}

void SslSocket::OnRead(char *Data, ssize_t Len)
{
	#ifdef _DEBUG
	if (d->RawLFCheck)
	{
		const char *End = Data + Len;
		while (Data < End)
		{
			LAssert(*Data != '\n' || d->LastWasCR);
			d->LastWasCR = *Data == '\r';
			Data++;
		}
	}
	#endif

	// Log(Data, Len, SocketMsgReceive);
}

ssize_t SslSocket::Write(const void *Data, ssize_t Len, int Flags)
{
	LMutex::Auto Lck(&Lock, _FL);

	if (!Library || d->Cancel->IsCancelled())
		return -1;

	if (!Bio)
	{
		DebugTrace("%s:%i - BIO is NULL\n", _FL);
		return -1;
	}

	int wr = 0;
	if (d->UseSSLrw)
	{
		if (Ssl)
		{
			uint64 Start = LCurrentTime();
			int To = GetTimeout();

			while (HasntTimedOut())
			{
				wr = Library->SSL_write(Ssl, Data, (int)Len);
				/*
				if (d->Logger)
				{
					LString msg;
					msg.Printf("........SSL_write(%i)=%i\n", (int)Len, (int)wr);
					d->Logger->Write(msg.Get(), msg.Length());
				}
				*/
				if (wr <= 0)
				{
					if (!Library->BIO_should_retry(Bio))
						break;
					if (d->IsBlocking)
						LSleep(1);
					else
						break;
				}
				else
				{
					DebugTrace("%s:%i - SSL_write(%p,%i)=%i\n", _FL, Data, Len, wr);
					OnWrite((const char*)Data, wr);
					break;
				}
			}
		}
		else
		{
			DebugTrace("%s:%i - No SSL\n", _FL);
		}
	}
	else
	{
		uint64 Start = LCurrentTime();
		int To = GetTimeout();
		while (HasntTimedOut())
		{
			if (!Library)
				break;
			wr = Library->BIO_write(Bio, Data, (int)Len);
			DebugTrace("%s:%i - BIO_write(%p,%i)=%i IsBlocking=%i\n", _FL, Data, Len, wr, d->IsBlocking);
			if (wr <= 0)
			{
				if (!Library->BIO_should_retry(Bio))
					break;
				if (d->IsBlocking)
					LSleep(1);
				else
					break;
			}
			else
			{
				OnWrite((const char*)Data, wr);
				break;
			}
		}			
	}
	
	if (wr > 0)
	{
		LStream *l = GetLogStream();
		if (l)
		{
			if (Flags & WriteSensitive)
				l->Write("********\r\n", 10);
			else
				l->Write(Data, wr);
		}
	}
	else if (Ssl)
	{	
		auto Err = Library->SSL_get_error(Ssl, wr);
		if (Err == SSL_ERROR_ZERO_RETURN ||
			Err == SSL_ERROR_SYSCALL)
		{
			DebugTrace("%s:%i - ::Write closing %i\n", _FL, wr);
			Close();
		}
		else if (Err != SSL_ERROR_WANT_WRITE)
		{
			char Buf[256] = "";
			char *e = Library->ERR_error_string(Err, Buf);
			DebugTrace("%s:%i - ::Write error %i, %s\n", _FL, Err, e);
			OnError(Err, e ? e : "ERR_error_string failed");
		}
	}

	return wr;
}

ssize_t SslSocket::Read(void *Data, ssize_t Len, int Flags)
{
	LMutex::Auto Lck(&Lock, _FL);

	if (!Library || d->Cancel->IsCancelled())
		return -1;

	if (Bio)
	{
		int r = 0;
		bool DidIo = false;
		if (d->UseSSLrw)
		{
			if (Ssl)
			{
				uint64 Start = LCurrentTime();
				int To = GetTimeout();
				while (HasntTimedOut())
				{
					r = Library->SSL_read(Ssl, Data, (int)Len);
					DidIo = true;
DebugTrace("%s:%i - SSL_read(%p,%i)=%i\n", _FL, Data, Len, r);
					if (r < 0)
					{
						if (!Library->BIO_should_retry(Bio))
						{
						DebugTrace("%s:%i - BIO_should_retry is false\n", _FL);
							break;
						}
						if (d->IsBlocking)
							LSleep(1);
						else
							break;
					}
					else
					{
						OnRead((char*)Data, r);
						break;
					}
				}
			}
			else
			{
DebugTrace("%s:%i - Ssl is NULL\n", _FL);
				r = -1;
			}
		}
		else
		{
			auto Start = LCurrentTime();
			auto To = GetTimeout();
			while (HasntTimedOut())
			{
				r = Library->BIO_read(Bio, Data, (int)Len);
				DidIo = true;
// DebugTrace("%s:%i - BIO_read(%p,%i)=%i\n", _FL, Data, Len, r);
				if (r < 0)
				{
					auto Retry = Library->BIO_should_retry(Bio);
// DebugTrace("%s:%i - BIO_should_retry=%i IsBlocking=%i\n", _FL, Retry, d->IsBlocking);
					if (!Retry)
					{
						Library->BIO_get_retry_reason(Bio);
						break;
					}
					if (d->IsBlocking)
						LSleep(10);
					else
						break;
				}
				else
				{
					if (r > 0)
						OnRead((char*)Data, r);
					break;
				}
			}
		}

		if (r > 0)
		{
			LStream *l = GetLogStream();
			if (l)
				l->Write(Data, r);
		}
		else if (Ssl && DidIo)
		{
			int Err = Library->SSL_get_error(Ssl, r);
DebugTrace("%s:%i - SSL_get_error = %i\n", _FL, Err);
			// SSL_ERROR_SYSCALL here is the peer vanishing without a close_notify,
			// which has to invalidate the socket or IsOpen() lies forever.
			if (Err == SSL_ERROR_ZERO_RETURN ||
				Err == SSL_ERROR_SYSCALL)
			{
				DebugTrace("%s:%i - ::Read closing %i\n", _FL, r);
				Close();
			}
			else if (Err != SSL_ERROR_WANT_READ)
			{
				char Buf[256];
				char *e = Library->ERR_error_string(Err, Buf);
				OnError(Err, e ? e : "ERR_error_string failed");
			}
		}
		return r;
	}

	return -1;
}

void SslSocket::OnError(int ErrorCode, const char *ErrorDescription)
{
DebugTrace("%s:%i - OnError=%i,%s\n", _FL, ErrorCode, ErrorDescription);
	LString s;
	s.Printf("Error %i: %s\n", ErrorCode, ErrorDescription);
	Log(s, s.Length(), SocketMsgError);
}

void SslSocket::DebugTrace(const char *fmt, ...)
{
	if (DebugLogging)
	{
		char Buffer[512];
		va_list Arg;
		va_start(Arg, fmt);
		int Ch = vsprintf_s(Buffer, sizeof(Buffer), fmt, Arg);
		va_end(Arg);
		
		if (Ch > 0)
		{
			LgiTrace("SSL:%p: %s", this, Buffer);
			OnInformation(Buffer);
		}
	}
}

void SslSocket::OnInformation(const char *Str)
{
	while (Str && *Str)
	{
		LAutoString a;
		const char *nl = Str;
		while (*nl && *nl != '\n')
			nl++;

		int Len = (int) (nl - Str + 2);
		a.Reset(new char[Len]);
		char *o;
		for (o = a; Str < nl; Str++)
		{
			if (*Str != '\r')
				*o++ = *Str;
		}
		*o++ = '\n';
		*o++ = 0;
		LAssert((o-a) <= Len);
				
		Log(a, -1, SocketMsgInfo);
		
		Str = *nl ? nl + 1 : nl;
	}
}

LString SslSocket::Random(int Len)
{
	LString s;
	s.Length(Len);
	auto r = Library ? Library->RAND_bytes((uint8_t*) s.Get(), Len) : 0;
	return r ? s : LString();
}
