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
    BIO* CryptoNative_CreateMemoryBio(void);
    void CryptoNative_EnsureLibSslInitialized(void);
    int32_t CryptoNative_EnsureOpenSslInitialized(void);
    int32_t CryptoNative_EvpDigestOneShot(const EVP_MD* type, const void* source, int32_t sourceSize, uint8_t* md, uint32_t* mdSize);
    const EVP_MD* CryptoNative_EvpMd5(void);
    int32_t CryptoNative_EvpMdSize(const EVP_MD* md);
    const EVP_MD* CryptoNative_EvpSha1(void);
    const EVP_MD* CryptoNative_EvpSha256(void);
    const EVP_MD* CryptoNative_EvpSha384(void);
    const EVP_MD* CryptoNative_EvpSha512(void);
    int32_t CryptoNative_GetMaxMdSize(void);
    int32_t CryptoNative_GetRandomBytes(uint8_t* buf, int32_t num);
    X509* CryptoNative_GetX509StackField(STACK_OF(X509) * stack, int loc);
    int32_t CryptoNative_GetX509StackFieldCount(STACK_OF(X509) * stack);
    int32_t CryptoNative_HmacOneShot(const EVP_MD* type, const uint8_t* key, int32_t keySize, const uint8_t* source, int32_t sourceSize, uint8_t* md,
                                     int32_t* mdSize);
    int32_t CryptoNative_IsSslRenegotiatePending(SSL* ssl);
    int32_t CryptoNative_IsSslStateOK(SSL* ssl);
    int64_t CryptoNative_OpenSslVersionNumber(void);
    X509* CryptoNative_ReadX509AsDerFromBio(BIO* bio);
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
    int32_t CryptoNative_X509CheckPurpose(X509* x, int32_t id, int32_t ca);
    void CryptoNative_X509Destroy(X509* a);
    X509* CryptoNative_X509UpRef(X509* x509);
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
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<CreateMemoryBio>g____PInvoke|25_0", nullptr,
                                   NativeCall<CryptoNative_CreateMemoryBio>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Crypto::<CreateMemoryBio>g____PInvoke|10_0", nullptr,
                                   NativeCall<CryptoNative_CreateMemoryBio>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::EnsureLibSslInitialized", nullptr, NativeCall<CryptoNative_EnsureLibSslInitialized>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/CryptoInitializer::EnsureOpenSslInitialized", nullptr,
                                   NativeCall<CryptoNative_EnsureOpenSslInitialized>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/CryptoInitializer::EnsureOpenSslInitialized", nullptr,
                                   NativeCall<CryptoNative_EnsureOpenSslInitialized>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::EvpDigestOneShot", nullptr, NativeCall<CryptoNative_EvpDigestOneShot>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::CryptoNative_EvpMd5", nullptr, NativeCall<CryptoNative_EvpMd5>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::EvpMdSize", nullptr, NativeCall<CryptoNative_EvpMdSize>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::CryptoNative_EvpSha1", nullptr, NativeCall<CryptoNative_EvpSha1>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::CryptoNative_EvpSha256", nullptr, NativeCall<CryptoNative_EvpSha256>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::CryptoNative_EvpSha384", nullptr, NativeCall<CryptoNative_EvpSha384>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::CryptoNative_EvpSha512", nullptr, NativeCall<CryptoNative_EvpSha512>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::GetMaxMdSize", nullptr, NativeCall<CryptoNative_GetMaxMdSize>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::CryptoNative_GetRandomBytes", nullptr,
                                   NativeCall<CryptoNative_GetRandomBytes>::run);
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
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::HmacOneShot", nullptr, NativeCall<CryptoNative_HmacOneShot>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<IsSslRenegotiatePending>g____PInvoke|26_0", nullptr,
                                   NativeCall<CryptoNative_IsSslRenegotiatePending>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<IsSslStateOK>g____PInvoke|31_0", nullptr, NativeCall<CryptoNative_IsSslStateOK>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/OpenSsl::OpenSslVersionNumber", nullptr,
                                   NativeCall<CryptoNative_OpenSslVersionNumber>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<ReadX509AsDerFromBio>g____PInvoke|44_0", nullptr,
                                   NativeCall<CryptoNative_ReadX509AsDerFromBio>::run);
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
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<X509CheckPurpose>g____PInvoke|467_0", nullptr,
                                   NativeCall<CryptoNative_X509CheckPurpose>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::X509Destroy", nullptr, NativeCall<CryptoNative_X509Destroy>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Crypto::X509Destroy", nullptr, NativeCall<CryptoNative_X509Destroy>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<X509UpRef>g____PInvoke|459_0", nullptr,
                                   NativeCall<CryptoNative_X509UpRef>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<X509UpRef>g____PInvoke|460_0", nullptr,
                                   NativeCall<CryptoNative_X509UpRef>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Crypto::<X509UpRef>g____PInvoke|97_0", nullptr, NativeCall<CryptoNative_X509UpRef>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Ssl::<SslCtxSetCaching>g____PInvoke|86_0", nullptr, NativeCall<configure_session_cache>::run);
}
} // namespace leanclr::pinvokes
#endif
