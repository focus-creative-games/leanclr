#include "build_config.h"
#if defined(LEANCLR_EXECUTION_FULL) && defined(__linux__)
#include "native_call.h"
#include "vm/pinvoke.h"
#include "linux_crypto.h"
#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/x509.h>
#include <openssl/ssl.h>

namespace leanclr::pinvokes
{
using X509Stack = STACK_OF(X509);
using X509NameStack = STACK_OF(X509_NAME);
enum SslProtocols : int32_t;
enum EncryptionPolicy : int32_t;
// C exports of the pinned .NET 10.0.8 OpenSSL shim.
extern "C"
{
    int32_t CryptoNative_BioCtrlPending(BIO* bio);
    int32_t CryptoNative_BioDestroy(BIO* a);
    BIO* CryptoNative_BioNewFile(const char* filename, const char* mode);
    int32_t CryptoNative_BioRead(BIO* b, void* buf, int32_t len);
    int32_t CryptoNative_BioSeek(BIO* bio, int32_t ofs);
    int32_t CryptoNative_BioTell(BIO* bio);
    int32_t CryptoNative_BioWrite(BIO* b, const void* buf, int32_t len);
    int32_t CryptoNative_CheckX509IpAddress(X509* x509, const uint8_t* addressBytes, int32_t addressBytesLen, const char* hostname, int32_t cchHostname);
    BIO* CryptoNative_CreateMemoryBio(void);
    void CryptoNative_EnsureLibSslInitialized(void);
    int32_t CryptoNative_EnsureOpenSslInitialized(void);
    void CryptoNative_ErrClearError(void);
    int32_t CryptoNative_EvpDigestOneShot(const EVP_MD* type, const void* source, int32_t sourceSize, uint8_t* md, uint32_t* mdSize);
    const EVP_MD* CryptoNative_EvpMd5(void);
    int32_t CryptoNative_EvpMdSize(const EVP_MD* md);
    const EVP_MD* CryptoNative_EvpSha1(void);
    const EVP_MD* CryptoNative_EvpSha256(void);
    const EVP_MD* CryptoNative_EvpSha384(void);
    const EVP_MD* CryptoNative_EvpSha512(void);
    int32_t CryptoNative_GetAsn1StringBytes(ASN1_STRING* asn1, uint8_t* pBuf, int32_t cBuf);
    int32_t CryptoNative_GetMaxMdSize(void);
    const ASN1_OBJECT* CryptoNative_GetObjectDefinitionByName(const char* friendlyName);
    int32_t CryptoNative_GetRandomBytes(uint8_t* buf, int32_t num);
    int32_t CryptoNative_GetX509NameRawBytes(X509_NAME* x509Name, uint8_t* pBuf, int32_t cBuf);
    const char* CryptoNative_GetX509RootStoreFile(uint8_t* defaultPath);
    const char* CryptoNative_GetX509RootStorePath(uint8_t* defaultPath);
    X509* CryptoNative_GetX509StackField(STACK_OF(X509) * stack, int loc);
    int32_t CryptoNative_GetX509StackFieldCount(STACK_OF(X509) * stack);
    int32_t CryptoNative_GetX509Thumbprint(X509* x509, uint8_t* pBuf, int32_t cBuf);
    int32_t CryptoNative_HmacOneShot(const EVP_MD* type, const uint8_t* key, int32_t keySize, const uint8_t* source, int32_t sourceSize, uint8_t* md,
                                     int32_t* mdSize);
    int32_t CryptoNative_IsSslRenegotiatePending(SSL* ssl);
    int32_t CryptoNative_IsSslStateOK(SSL* ssl);
    int32_t CryptoNative_LookupFriendlyNameByOid(const char* oidValue, const char** friendlyName);
    STACK_OF(X509) * CryptoNative_NewX509Stack(void);
    int32_t CryptoNative_ObjObj2Txt(char* buf, int32_t buf_len, const ASN1_OBJECT* a);
    int32_t CryptoNative_ObjTxt2Nid(const char* sn);
    int64_t CryptoNative_OpenSslVersionNumber(void);
    X509* CryptoNative_PemReadX509FromBio(BIO* bio);
    int32_t CryptoNative_PushX509StackField(STACK_OF(X509) * stack, X509* x509);
    X509* CryptoNative_ReadX509AsDerFromBio(BIO* bio);
    void CryptoNative_RecursiveFreeX509Stack(STACK_OF(X509) * stack);
    SSL* CryptoNative_SslCreate(SSL_CTX* ctx);
    SSL_CTX* CryptoNative_SslCtxCreate(const SSL_METHOD* method);
    void CryptoNative_SslCtxDestroy(SSL_CTX* ctx);
    void* CryptoNative_SslCtxGetData(SSL_CTX* ctx);
    int32_t CryptoNative_SslCtxSetCiphers(SSL_CTX* ctx, const char* cipherList, const char* cipherSuites);
    int32_t CryptoNative_SslCtxSetData(SSL_CTX* ctx, void* ptr);
    void CryptoNative_SslCtxSetDefaultOcspCallback(SSL_CTX* ctx);
    int32_t CryptoNative_SslCtxSetEncryptionPolicy(SSL_CTX* ctx, EncryptionPolicy policy);
    void CryptoNative_SslCtxSetProtocolOptions(SSL_CTX* ctx, SslProtocols protocols);
    void CryptoNative_SslCtxSetQuietShutdown(SSL_CTX* ctx);
    void CryptoNative_SslDestroy(SSL* ssl);
    int32_t CryptoNative_SslDoHandshake(SSL* ssl, int32_t* error);
    void CryptoNative_SslGet0AlpnSelected(SSL* ssl, const uint8_t** protocol, uint32_t* len);
    int32_t CryptoNative_SslGetCurrentCipherId(SSL* ssl, int32_t* cipherId);
    void* CryptoNative_SslGetData(SSL* ssl);
    int32_t CryptoNative_SslGetError(SSL* ssl, int32_t ret);
    X509Stack* CryptoNative_SslGetPeerCertChain(SSL* ssl);
    X509* CryptoNative_SslGetPeerCertificate(SSL* ssl);
    const char* CryptoNative_SslGetVersion(SSL* ssl);
    int32_t CryptoNative_SslRead(SSL* ssl, void* buf, int32_t num, int32_t* error);
    int32_t CryptoNative_SslSessionReused(SSL* ssl);
    void CryptoNative_SslSetBio(SSL* ssl, BIO* rbio, BIO* wbio);
    void CryptoNative_SslSetClientCertCallback(SSL* ssl, int set);
    void CryptoNative_SslSetConnectState(SSL* ssl);
    int32_t CryptoNative_SslSetData(SSL* ssl, void* ptr);
    void CryptoNative_SslSetPostHandshakeAuth(SSL* ssl, int32_t val);
    int32_t CryptoNative_SslSetTlsExtHostName(SSL* ssl, uint8_t* name);
    int32_t CryptoNative_SslShutdown(SSL* ssl);
    const SSL_METHOD* CryptoNative_SslV2_3Method(void);
    int32_t CryptoNative_SslWrite(SSL* ssl, const void* buf, int32_t num, int32_t* error);
    int32_t CryptoNative_Tls13Supported(void);
    X509_STORE* CryptoNative_X509ChainNew(X509Stack* systemTrust, X509Stack* userTrust);
    int32_t CryptoNative_X509CheckPurpose(X509* x, int32_t id, int32_t ca);
    void CryptoNative_X509Destroy(X509* a);
    ASN1_OCTET_STRING* CryptoNative_X509ExtensionGetData(X509_EXTENSION* x);
    ASN1_OBJECT* CryptoNative_X509ExtensionGetOid(X509_EXTENSION* x);
    ASN1_OCTET_STRING* CryptoNative_X509FindExtensionData(X509* x, int32_t nid);
    X509_EXTENSION* CryptoNative_X509GetExt(X509* x, int32_t loc);
    int32_t CryptoNative_X509GetExtCount(X509* x);
    X509_NAME* CryptoNative_X509GetIssuerName(X509* x509);
    X509_NAME* CryptoNative_X509GetSubjectName(X509* x509);
    int32_t CryptoNative_X509StackAddDirectoryStore(X509Stack* stack, char* storePath);
    int32_t CryptoNative_X509StackAddMultiple(X509Stack* dest, X509Stack* src);
    int32_t CryptoNative_X509StoreCtxCommitToChain(X509_STORE_CTX* storeCtx);
    X509_STORE_CTX* CryptoNative_X509StoreCtxCreate(void);
    void CryptoNative_X509StoreCtxDestroy(X509_STORE_CTX* v);
    void* CryptoNative_X509StoreCtxGetAppData(X509_STORE_CTX* ctx);
    X509Stack* CryptoNative_X509StoreCtxGetChain(X509_STORE_CTX* ctx);
    X509* CryptoNative_X509StoreCtxGetCurrentCert(X509_STORE_CTX* ctx);
    int32_t CryptoNative_X509StoreCtxGetError(X509_STORE_CTX* ctx);
    int32_t CryptoNative_X509StoreCtxGetErrorDepth(X509_STORE_CTX* ctx);
    X509Stack* CryptoNative_X509StoreCtxGetSharedUntrusted(X509_STORE_CTX* ctx);
    int32_t CryptoNative_X509StoreCtxInit(X509_STORE_CTX* ctx, X509_STORE* store, X509* x509, X509Stack* extraStore);
    int32_t CryptoNative_X509StoreCtxRebuildChain(X509_STORE_CTX* ctx);
    int32_t CryptoNative_X509StoreCtxReset(X509_STORE_CTX* ctx);
    void CryptoNative_X509StoreDestroy(X509_STORE* v);
    int32_t CryptoNative_X509StoreSetVerifyTime(X509_STORE* ctx, int32_t year, int32_t month, int32_t day, int32_t hour, int32_t minute, int32_t second,
                                                int32_t isDst);
    X509* CryptoNative_X509UpRef(X509* x509);
    int32_t CryptoNative_X509VerifyCert(X509_STORE_CTX* ctx);
    const char* CryptoNative_X509VerifyCertErrorString(int32_t n);
}

// Session tickets can require reverse managed callbacks. Until these callbacks
// can be owned for the SSL_CTX lifetime, negotiate a fresh authenticated session.
static int configure_session_cache(SSL_CTX* ctx, int, int, int, uint8_t*, void*, void*)
{
    SSL_CTX_set_session_cache_mode(ctx, SSL_SESS_CACHE_OFF);
    SSL_CTX_set_options(ctx, SSL_OP_NO_TICKET);
    return 1;
}

void register_linux_crypto()
{
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Crypto::<BioCtrlPending>g____PInvoke|22_0", nullptr,
                                   NativeCall<CryptoNative_BioCtrlPending>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<BioDestroy>g____PInvoke|27_0", nullptr,
                                   NativeCall<CryptoNative_BioDestroy>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Crypto::<BioDestroy>g____PInvoke|12_0", nullptr, NativeCall<CryptoNative_BioDestroy>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<BioNewFile>g____PInvoke|26_0", nullptr,
                                   NativeCall<CryptoNative_BioNewFile>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Crypto::<BioRead>g____PInvoke|16_0", nullptr, NativeCall<CryptoNative_BioRead>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<BioSeek>g____PInvoke|41_0", nullptr, NativeCall<CryptoNative_BioSeek>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<CryptoNative_BioTell>g____PInvoke|39_0", nullptr,
                                   NativeCall<CryptoNative_BioTell>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<BioWrite>g____PInvoke|33_0", nullptr,
                                   NativeCall<CryptoNative_BioWrite>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<BioWrite>g____PInvoke|35_0", nullptr,
                                   NativeCall<CryptoNative_BioWrite>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<BioWrite>g____PInvoke|33_0", nullptr, NativeCall<CryptoNative_BioWrite>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Crypto::<CheckX509IpAddress>g____PInvoke|54_0", nullptr,
                                   NativeCall<CryptoNative_CheckX509IpAddress>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<CreateMemoryBio>g____PInvoke|25_0", nullptr,
                                   NativeCall<CryptoNative_CreateMemoryBio>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Crypto::<CreateMemoryBio>g____PInvoke|10_0", nullptr,
                                   NativeCall<CryptoNative_CreateMemoryBio>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::EnsureLibSslInitialized", nullptr, NativeCall<CryptoNative_EnsureLibSslInitialized>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/CryptoInitializer::EnsureOpenSslInitialized", nullptr,
                                   NativeCall<CryptoNative_EnsureOpenSslInitialized>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/CryptoInitializer::EnsureOpenSslInitialized", nullptr,
                                   NativeCall<CryptoNative_EnsureOpenSslInitialized>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::ErrClearError", nullptr, NativeCall<CryptoNative_ErrClearError>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Crypto::ErrClearError", nullptr, NativeCall<CryptoNative_ErrClearError>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::EvpDigestOneShot", nullptr, NativeCall<CryptoNative_EvpDigestOneShot>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::CryptoNative_EvpMd5", nullptr, NativeCall<CryptoNative_EvpMd5>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::EvpMdSize", nullptr, NativeCall<CryptoNative_EvpMdSize>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::CryptoNative_EvpSha1", nullptr, NativeCall<CryptoNative_EvpSha1>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::CryptoNative_EvpSha256", nullptr, NativeCall<CryptoNative_EvpSha256>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::CryptoNative_EvpSha384", nullptr, NativeCall<CryptoNative_EvpSha384>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::CryptoNative_EvpSha512", nullptr, NativeCall<CryptoNative_EvpSha512>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<GetAsn1StringBytes>g____PInvoke|49_0", nullptr,
                                   NativeCall<CryptoNative_GetAsn1StringBytes>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::GetMaxMdSize", nullptr, NativeCall<CryptoNative_GetMaxMdSize>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<CryptoNative_GetObjectDefinitionByName>g____PInvoke|2_0", nullptr,
                                   NativeCall<CryptoNative_GetObjectDefinitionByName>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::CryptoNative_GetRandomBytes", nullptr,
                                   NativeCall<CryptoNative_GetRandomBytes>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<GetX509NameRawBytes>g____PInvoke|43_0", nullptr,
                                   NativeCall<CryptoNative_GetX509NameRawBytes>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Crypto::<GetX509NameRawBytes>g____PInvoke|147_0", nullptr,
                                   NativeCall<CryptoNative_GetX509NameRawBytes>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::GetX509RootStoreFile_private", nullptr,
                                   NativeCall<CryptoNative_GetX509RootStoreFile>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::GetX509RootStorePath_private", nullptr,
                                   NativeCall<CryptoNative_GetX509RootStorePath>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<GetX509StackField>g____PInvoke|514_0", nullptr,
                                   NativeCall<CryptoNative_GetX509StackField>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<GetX509StackField>g____PInvoke|515_0", nullptr,
                                   NativeCall<CryptoNative_GetX509StackField>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Crypto::<GetX509StackField>g____PInvoke|158_0", nullptr,
                                   NativeCall<CryptoNative_GetX509StackField>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<GetX509StackFieldCount>g____PInvoke|512_0", nullptr,
                                   NativeCall<CryptoNative_GetX509StackFieldCount>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<GetX509StackFieldCount>g____PInvoke|513_0", nullptr,
                                   NativeCall<CryptoNative_GetX509StackFieldCount>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Crypto::<GetX509StackFieldCount>g____PInvoke|156_0", nullptr,
                                   NativeCall<CryptoNative_GetX509StackFieldCount>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<GetX509Thumbprint>g____PInvoke|42_0", nullptr,
                                   NativeCall<CryptoNative_GetX509Thumbprint>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::HmacOneShot", nullptr, NativeCall<CryptoNative_HmacOneShot>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<IsSslRenegotiatePending>g____PInvoke|26_0", nullptr,
                                   NativeCall<CryptoNative_IsSslRenegotiatePending>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<IsSslStateOK>g____PInvoke|31_0", nullptr, NativeCall<CryptoNative_IsSslStateOK>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<LookupFriendlyNameByOid>g____PInvoke|413_0", nullptr,
                                   NativeCall<CryptoNative_LookupFriendlyNameByOid>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<NewX509Stack>g____PInvoke|510_0", nullptr,
                                   NativeCall<CryptoNative_NewX509Stack>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::ObjObj2Txt", nullptr, NativeCall<CryptoNative_ObjObj2Txt>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<ObjTxt2Nid>g____PInvoke|15_0", nullptr,
                                   NativeCall<CryptoNative_ObjTxt2Nid>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/OpenSsl::OpenSslVersionNumber", nullptr,
                                   NativeCall<CryptoNative_OpenSslVersionNumber>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<PemReadX509FromBio>g____PInvoke|461_0", nullptr,
                                   NativeCall<CryptoNative_PemReadX509FromBio>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<PushX509StackField>g____PInvoke|50_0", nullptr,
                                   NativeCall<CryptoNative_PushX509StackField>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<PushX509StackField>g____PInvoke|51_0", nullptr,
                                   NativeCall<CryptoNative_PushX509StackField>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<ReadX509AsDerFromBio>g____PInvoke|44_0", nullptr,
                                   NativeCall<CryptoNative_ReadX509AsDerFromBio>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::RecursiveFreeX509Stack", nullptr,
                                   NativeCall<CryptoNative_RecursiveFreeX509Stack>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslCreate>g____PInvoke|7_0", nullptr, NativeCall<CryptoNative_SslCreate>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslCtxCreate>g____PInvoke|79_0", nullptr, NativeCall<CryptoNative_SslCtxCreate>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::SslCtxDestroy", nullptr, NativeCall<CryptoNative_SslCtxDestroy>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::SslCtxGetData", nullptr, NativeCall<CryptoNative_SslCtxGetData>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslCtxSetCiphers>g____PInvoke|96_0", nullptr,
                                   NativeCall<CryptoNative_SslCtxSetCiphers>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::SslCtxSetData", nullptr, NativeCall<CryptoNative_SslCtxSetData>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslCtxSetData>g____PInvoke|82_0", nullptr, NativeCall<CryptoNative_SslCtxSetData>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslCtxSetDefaultOcspCallback>g____PInvoke|98_0", nullptr,
                                   NativeCall<CryptoNative_SslCtxSetDefaultOcspCallback>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SetEncryptionPolicy>g____PInvoke|97_0", nullptr,
                                   NativeCall<CryptoNative_SslCtxSetEncryptionPolicy>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslCtxSetProtocolOptions>g____PInvoke|90_0", nullptr,
                                   NativeCall<CryptoNative_SslCtxSetProtocolOptions>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslCtxSetQuietShutdown>g____PInvoke|95_0", nullptr,
                                   NativeCall<CryptoNative_SslCtxSetQuietShutdown>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::SslDestroy", nullptr, NativeCall<CryptoNative_SslDestroy>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslDoHandshake>g____PInvoke|30_0", nullptr,
                                   NativeCall<CryptoNative_SslDoHandshake>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslGetAlpnSelected>g____PInvoke|19_0", nullptr,
                                   NativeCall<CryptoNative_SslGet0AlpnSelected>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslGetCurrentCipherId>g____PInvoke|44_0", nullptr,
                                   NativeCall<CryptoNative_SslGetCurrentCipherId>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::SslGetData", nullptr, NativeCall<CryptoNative_SslGetData>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslGetError>g____PInvoke|8_0", nullptr, NativeCall<CryptoNative_SslGetError>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslGetPeerCertChain_private>g____PInvoke|37_0", nullptr,
                                   NativeCall<CryptoNative_SslGetPeerCertChain>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslGetPeerCertificate>g____PInvoke|34_0", nullptr,
                                   NativeCall<CryptoNative_SslGetPeerCertificate>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslGetVersion>g____PInvoke|15_0", nullptr, NativeCall<CryptoNative_SslGetVersion>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslRead>g____PInvoke|22_0", nullptr, NativeCall<CryptoNative_SslRead>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslSessionReused>g____PInvoke|41_0", nullptr,
                                   NativeCall<CryptoNative_SslSessionReused>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslSetBio>g____PInvoke|29_0", nullptr, NativeCall<CryptoNative_SslSetBio>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslSetClientCertCallback>g____PInvoke|54_0", nullptr,
                                   NativeCall<CryptoNative_SslSetClientCertCallback>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslSetConnectState>g____PInvoke|12_0", nullptr,
                                   NativeCall<CryptoNative_SslSetConnectState>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::SslSetData", nullptr, NativeCall<CryptoNative_SslSetData>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslSetData>g____PInvoke|50_0", nullptr, NativeCall<CryptoNative_SslSetData>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslSetPostHandshakeAuth>g____PInvoke|55_0", nullptr,
                                   NativeCall<CryptoNative_SslSetPostHandshakeAuth>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslSetTlsExtHostName>g____PInvoke|16_0", nullptr,
                                   NativeCall<CryptoNative_SslSetTlsExtHostName>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::SslShutdown", nullptr, NativeCall<CryptoNative_SslShutdown>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslShutdown>g____PInvoke|28_0", nullptr, NativeCall<CryptoNative_SslShutdown>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::SslV2_3Method", nullptr, NativeCall<CryptoNative_SslV2_3Method>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslWrite>g____PInvoke|21_0", nullptr, NativeCall<CryptoNative_SslWrite>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::Tls13SupportedImpl", nullptr, NativeCall<CryptoNative_Tls13Supported>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<CryptoNative_X509ChainNew>g____PInvoke|476_0", nullptr,
                                   NativeCall<CryptoNative_X509ChainNew>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<X509CheckPurpose>g____PInvoke|467_0", nullptr,
                                   NativeCall<CryptoNative_X509CheckPurpose>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::X509Destroy", nullptr, NativeCall<CryptoNative_X509Destroy>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Crypto::X509Destroy", nullptr, NativeCall<CryptoNative_X509Destroy>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::X509ExtensionGetData", nullptr,
                                   NativeCall<CryptoNative_X509ExtensionGetData>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::X509ExtensionGetOid", nullptr,
                                   NativeCall<CryptoNative_X509ExtensionGetOid>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<CryptoNative_X509FindExtensionData>g____PInvoke|469_0", nullptr,
                                   NativeCall<CryptoNative_X509FindExtensionData>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<X509GetExt>g____PInvoke|472_0", nullptr,
                                   NativeCall<CryptoNative_X509GetExt>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<X509GetExtCount>g____PInvoke|471_0", nullptr,
                                   NativeCall<CryptoNative_X509GetExtCount>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<X509GetIssuerName>g____PInvoke|465_0", nullptr,
                                   NativeCall<CryptoNative_X509GetIssuerName>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<X509GetSubjectName>g____PInvoke|466_0", nullptr,
                                   NativeCall<CryptoNative_X509GetSubjectName>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<CryptoNative_X509StackAddDirectoryStore>g____PInvoke|516_0", nullptr,
                                   NativeCall<CryptoNative_X509StackAddDirectoryStore>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<CryptoNative_X509StackAddMultiple>g____PInvoke|518_0", nullptr,
                                   NativeCall<CryptoNative_X509StackAddMultiple>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<CryptoNative_X509StoreCtxCommitToChain>g____PInvoke|524_0", nullptr,
                                   NativeCall<CryptoNative_X509StoreCtxCommitToChain>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<X509StoreCtxCreate>g____PInvoke|520_0", nullptr,
                                   NativeCall<CryptoNative_X509StoreCtxCreate>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::X509StoreCtxDestroy", nullptr,
                                   NativeCall<CryptoNative_X509StoreCtxDestroy>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<X509StoreCtxGetAppData>g____PInvoke|494_0", nullptr,
                                   NativeCall<CryptoNative_X509StoreCtxGetAppData>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<X509StoreCtxGetChain>g____PInvoke|522_0", nullptr,
                                   NativeCall<CryptoNative_X509StoreCtxGetChain>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<X509StoreCtxGetCurrentCert>g____PInvoke|523_0", nullptr,
                                   NativeCall<CryptoNative_X509StoreCtxGetCurrentCert>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<CryptoNative_X509StoreCtxGetError>g____PInvoke|485_0", nullptr,
                                   NativeCall<CryptoNative_X509StoreCtxGetError>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<X509StoreCtxGetErrorDepth>g____PInvoke|491_0", nullptr,
                                   NativeCall<CryptoNative_X509StoreCtxGetErrorDepth>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<X509StoreCtxGetSharedUntrusted_private>g____PInvoke|528_0", nullptr,
                                   NativeCall<CryptoNative_X509StoreCtxGetSharedUntrusted>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<X509StoreCtxInit>g____PInvoke|482_0", nullptr,
                                   NativeCall<CryptoNative_X509StoreCtxInit>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<CryptoNative_X509StoreCtxRebuildChain>g____PInvoke|489_0", nullptr,
                                   NativeCall<CryptoNative_X509StoreCtxRebuildChain>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<CryptoNative_X509StoreCtxReset>g____PInvoke|487_0", nullptr,
                                   NativeCall<CryptoNative_X509StoreCtxReset>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::X509StoreDestroy", nullptr, NativeCall<CryptoNative_X509StoreDestroy>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<CryptoNative_X509StoreSetVerifyTime>g____PInvoke|56_0", nullptr,
                                   NativeCall<CryptoNative_X509StoreSetVerifyTime>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<X509UpRef>g____PInvoke|459_0", nullptr,
                                   NativeCall<CryptoNative_X509UpRef>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<X509UpRef>g____PInvoke|460_0", nullptr,
                                   NativeCall<CryptoNative_X509UpRef>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Crypto::<X509UpRef>g____PInvoke|97_0", nullptr, NativeCall<CryptoNative_X509UpRef>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<CryptoNative_X509VerifyCert>g____PInvoke|483_0", nullptr,
                                   NativeCall<CryptoNative_X509VerifyCert>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::CryptoNative_X509VerifyCertErrorString", nullptr,
                                   NativeCall<CryptoNative_X509VerifyCertErrorString>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslCtxSetCaching>g____PInvoke|86_0", nullptr, NativeCall<configure_session_cache>::run);
}
} // namespace leanclr::pinvokes
#endif
