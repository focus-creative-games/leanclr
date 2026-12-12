#include "build_config.h"
#if defined(LEANCLR_EXECUTION_FULL) && defined(LEANCLR_PLATFORM_WIN)
#include "native_call.h"
#include "vm/pinvoke.h"
#include "windows_tls.h"

#define WIN32_LEAN_AND_MEAN
#define SECURITY_WIN32
#include <windows.h>
#include <wincrypt.h>
#include <security.h>

namespace leanclr::pinvokes
{
// Managed names and overload ordinals correspond to the pinned .NET 10.0.8
// LibraryImport stubs. Native function types come from the platform SDK.
void register_windows_tls()
{
    vm::PInvokes::register_pinvoke("[System.Private.CoreLib]Interop/Kernel32::FileTimeToSystemTime", nullptr, NativeCall<::FileTimeToSystemTime>::run);
    vm::PInvokes::register_pinvoke("[System.Private.CoreLib]Interop/Kernel32::SystemTimeToFileTime", nullptr, NativeCall<::SystemTimeToFileTime>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Kernel32::<FormatMessage>g____PInvoke|6_0", nullptr,
                                   NativeCall<::FormatMessageW>::run);
    vm::PInvokes::register_pinvoke("[System.Private.CoreLib]Interop/Kernel32::LocalFree", nullptr, NativeCall<::LocalFree>::run);
    vm::PInvokes::register_pinvoke("[System.Private.CoreLib]Interop/Kernel32::<FormatMessage>g____PInvoke|305_0", nullptr, NativeCall<::FormatMessageW>::run);
    vm::PInvokes::register_pinvoke("[System.Private.CoreLib]Interop/Advapi32::<OpenProcessToken>g____PInvoke|58_0", nullptr,
                                   NativeCall<::OpenProcessToken>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Principal.Windows]Interop/Advapi32::<OpenProcessToken>g____PInvoke|0_0", nullptr,
                                   NativeCall<::OpenProcessToken>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Kernel32::<CloseHandle>g____PInvoke|0_0", nullptr, NativeCall<::CloseHandle>::run);
    vm::PInvokes::register_pinvoke("[System.Private.CoreLib]Interop/Kernel32::GetCurrentProcess", nullptr, NativeCall<::GetCurrentProcess>::run);
    vm::PInvokes::register_pinvoke("[System.Private.CoreLib]Interop/Kernel32::GetCurrentThread", nullptr, NativeCall<::GetCurrentThread>::run);
    vm::PInvokes::register_pinvoke("[System.Private.CoreLib]Interop/Kernel32::<CloseHandle>g____PInvoke|277_0", nullptr, NativeCall<::CloseHandle>::run);
    vm::PInvokes::register_pinvoke("[System.Private.CoreLib]Interop/Normaliz::<IdnToAscii>g____PInvoke|0_0", nullptr, NativeCall<::IdnToAscii>::run);
    vm::PInvokes::register_pinvoke("[System.Private.CoreLib]Interop/Normaliz::<IdnToUnicode>g____PInvoke|1_0", nullptr, NativeCall<::IdnToUnicode>::run);
    vm::PInvokes::register_pinvoke("[System.Private.CoreLib]Interop/Advapi32::<GetTokenInformation>g____PInvoke|55_0", nullptr,
                                   NativeCall<::GetTokenInformation>::run);
    vm::PInvokes::register_pinvoke("[System.Private.CoreLib]Interop/Advapi32::<GetTokenInformation>g____PInvoke|56_0", nullptr,
                                   NativeCall<::GetTokenInformation>::run);
    vm::PInvokes::register_pinvoke("[System.Private.CoreLib]Interop/Advapi32::<OpenThreadToken>g____PInvoke|59_0", nullptr, NativeCall<::OpenThreadToken>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Principal.Windows]Interop/Kernel32::GetCurrentProcess", nullptr, NativeCall<::GetCurrentProcess>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Principal.Windows]Interop/Kernel32::GetCurrentThread", nullptr, NativeCall<::GetCurrentThread>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Principal.Windows]Interop/Kernel32::<CloseHandle>g____PInvoke|3_0", nullptr,
                                   NativeCall<::CloseHandle>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Principal.Windows]Interop/Advapi32::<GetTokenInformation>g____PInvoke|1_0", nullptr,
                                   NativeCall<::GetTokenInformation>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Principal.Windows]Interop/Advapi32::<GetTokenInformation>g____PInvoke|2_0", nullptr,
                                   NativeCall<::GetTokenInformation>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Principal.Windows]Interop/Advapi32::<DuplicateTokenEx>g____PInvoke|4_0", nullptr,
                                   NativeCall<::DuplicateTokenEx>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Principal.Windows]Interop/Advapi32::<OpenThreadToken>g____PInvoke|22_0", nullptr,
                                   NativeCall<::OpenThreadToken>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Principal.Windows]Interop/Advapi32::<RevertToSelf>g____PInvoke|24_0", nullptr,
                                   NativeCall<::RevertToSelf>::run);
    vm::PInvokes::register_pinvoke("[System.Private.CoreLib]Interop/Kernel32::<FreeLibrary>g____PInvoke|120_0", nullptr, NativeCall<::FreeLibrary>::run);
    vm::PInvokes::register_pinvoke("[System.Private.CoreLib]Interop/Kernel32::<GetSystemDirectoryW>g____PInvoke|153_0", nullptr,
                                   NativeCall<::GetSystemDirectoryW>::run);
    vm::PInvokes::register_pinvoke("[System.Private.CoreLib]Interop/Kernel32::<LoadLibraryEx>g____PInvoke|164_0", nullptr, NativeCall<::LoadLibraryExW>::run);
    vm::PInvokes::register_pinvoke("[System.Private.CoreLib]Interop/User32::<LoadString>g____PInvoke|207_0", nullptr, NativeCall<::LoadStringW>::run);
    vm::PInvokes::register_pinvoke("[System.Private.CoreLib]Interop/Advapi32::RegCloseKey", nullptr, NativeCall<::RegCloseKey>::run);
    vm::PInvokes::register_pinvoke("[System.Private.CoreLib]Interop/Advapi32::<RegEnumKeyEx>g____PInvoke|64_0", nullptr, NativeCall<::RegEnumKeyExW>::run);
    vm::PInvokes::register_pinvoke("[System.Private.CoreLib]Interop/Advapi32::<RegOpenKeyEx>g____PInvoke|71_0", nullptr, NativeCall<::RegOpenKeyExW>::run);
    vm::PInvokes::register_pinvoke("[System.Private.CoreLib]Interop/Advapi32::<RegQueryValueEx>g____PInvoke|74_0", nullptr,
                                   NativeCall<::RegQueryValueExW>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/SspiCli::<AcceptSecurityContext>g____PInvoke|27_0", nullptr,
                                   NativeCall<::AcceptSecurityContext>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/SspiCli::<AcquireCredentialsHandleW>g____PInvoke|31_0", nullptr,
                                   NativeCall<::AcquireCredentialsHandleW>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/SspiCli::<AcquireCredentialsHandleW>g____PInvoke|32_0", nullptr,
                                   NativeCall<::AcquireCredentialsHandleW>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/SspiCli::<AcquireCredentialsHandleW>g____PInvoke|33_0", nullptr,
                                   NativeCall<::AcquireCredentialsHandleW>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/SspiCli::<AcquireCredentialsHandleW>g____PInvoke|34_0", nullptr,
                                   NativeCall<::AcquireCredentialsHandleW>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/SspiCli::<ApplyControlToken>g____PInvoke|37_0", nullptr, NativeCall<::ApplyControlToken>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Crypt32::<CertDuplicateCertificateContext>g____PInvoke|19_0", nullptr,
                                   NativeCall<::CertDuplicateCertificateContext>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Crypt32::<CertEnumCertificatesInStore>g____PInvoke|16_0", nullptr,
                                   NativeCall<::CertEnumCertificatesInStore>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Crypt32::<CertFreeCertificateContext>g____PInvoke|7_0", nullptr,
                                   NativeCall<::CertFreeCertificateContext>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Crypt32::<CertGetCertificateContextProperty>g____PInvoke|20_0", nullptr,
                                   NativeCall<::CertGetCertificateContextProperty>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/Crypt32::<CertVerifyCertificateChainPolicy>g____PInvoke|8_0", nullptr,
                                   NativeCall<::CertVerifyCertificateChainPolicy>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/SspiCli::<DecryptMessage>g____PInvoke|20_0", nullptr, NativeCall<::DecryptMessage>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/SspiCli::<DeleteSecurityContext>g____PInvoke|26_0", nullptr,
                                   NativeCall<::DeleteSecurityContext>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/SspiCli::<EncryptMessage>g____PInvoke|19_0", nullptr, NativeCall<::EncryptMessage>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/SspiCli::<EnumerateSecurityPackagesW>g____PInvoke|30_0", nullptr,
                                   NativeCall<::EnumerateSecurityPackagesW>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/SspiCli::<FreeContextBuffer>g____PInvoke|24_0", nullptr, NativeCall<::FreeContextBuffer>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/SspiCli::<FreeCredentialsHandle>g____PInvoke|25_0", nullptr,
                                   NativeCall<::FreeCredentialsHandle>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/SspiCli::<InitializeSecurityContextW>g____PInvoke|35_0", nullptr,
                                   NativeCall<::InitializeSecurityContextW>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Security]Interop/SspiCli::<QueryContextAttributesW>g____PInvoke|28_0", nullptr,
                                   NativeCall<::QueryContextAttributesW>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CertAddCertificateContextToStore>g____PInvoke|6_0", nullptr,
                                   NativeCall<::CertAddCertificateContextToStore>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CertAddCertificateLinkToStore>g____PInvoke|7_0", nullptr,
                                   NativeCall<::CertAddCertificateLinkToStore>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CertCloseStore>g____PInvoke|9_0", nullptr,
                                   NativeCall<::CertCloseStore>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CertCreateCertificateChainEngine>g____PInvoke|14_0", nullptr,
                                   NativeCall<::CertCreateCertificateChainEngine>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CertDuplicateCertificateContext>g____PInvoke|17_0", nullptr,
                                   NativeCall<::CertDuplicateCertificateContext>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CertDuplicateCertificateContextWithKeyContainerDeletion>g____PInvoke|18_0",
                                   nullptr, NativeCall<::CertDuplicateCertificateContext>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CertDuplicateStore>g____PInvoke|19_0", nullptr,
                                   NativeCall<::CertDuplicateStore>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CertEnumCertificatesInStore>g____PInvoke|21_0", nullptr,
                                   NativeCall<::CertEnumCertificatesInStore>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CertFindCertificateInStore>g____PInvoke|22_0", nullptr,
                                   NativeCall<::CertFindCertificateInStore>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CertFindExtension>g____PInvoke|23_0", nullptr,
                                   NativeCall<::CertFindExtension>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CertFreeCertificateChain>g____PInvoke|26_0", nullptr,
                                   NativeCall<::CertFreeCertificateChain>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::CertFreeCertificateChainEngine", nullptr,
                                   NativeCall<::CertFreeCertificateChainEngine>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CertFreeCertificateContext>g____PInvoke|41_0", nullptr,
                                   NativeCall<::CertFreeCertificateContext>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CertGetCertificateChain>g____PInvoke|28_0", nullptr,
                                   NativeCall<::CertGetCertificateChain>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CertGetCertificateContextProperty>g____PInvoke|33_0", nullptr,
                                   NativeCall<::CertGetCertificateContextProperty>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CertGetCertificateContextProperty>g____PInvoke|35_0", nullptr,
                                   NativeCall<::CertGetCertificateContextProperty>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CertGetCertificateContextProperty>g____PInvoke|36_0", nullptr,
                                   NativeCall<::CertGetCertificateContextProperty>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CertGetCertificateContextPropertyPtr>g____PInvoke|34_0", nullptr,
                                   NativeCall<::CertGetCertificateContextProperty>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CertGetCertificateContextPropertyString>g____PInvoke|37_0", nullptr,
                                   NativeCall<::CertGetCertificateContextProperty>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CertGetIntendedKeyUsage>g____PInvoke|38_0", nullptr,
                                   NativeCall<::CertGetIntendedKeyUsage>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CertGetNameString>g____PInvoke|39_0", nullptr,
                                   NativeCall<::CertGetNameStringW>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CertGetValidUsages>g____PInvoke|40_0", nullptr,
                                   NativeCall<::CertGetValidUsages>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CertNameToStr>g____PInvoke|53_0", nullptr,
                                   NativeCall<::CertNameToStrW>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CertOpenStore>g____PInvoke|55_0", nullptr,
                                   NativeCall<::CertOpenStore>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CertVerifyCertificateChainPolicy>g____PInvoke|42_0", nullptr,
                                   NativeCall<::CertVerifyCertificateChainPolicy>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CertVerifyTimeValidity>g____PInvoke|69_0", nullptr,
                                   NativeCall<::CertVerifyTimeValidity>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CryptDecodeObjectPointer>g____PInvoke|81_0", nullptr,
                                   NativeCall<::CryptDecodeObject>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CryptDecodeObjectPointer>g____PInvoke|82_0", nullptr,
                                   NativeCall<::CryptDecodeObject>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CryptMsgClose>g____PInvoke|93_0", nullptr,
                                   NativeCall<::CryptMsgClose>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CryptQueryObject>g____PInvoke|100_0", nullptr,
                                   NativeCall<::CryptQueryObject>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CryptQueryObject>g____PInvoke|101_0", nullptr,
                                   NativeCall<::CryptQueryObject>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CryptQueryObject>g____PInvoke|102_0", nullptr,
                                   NativeCall<::CryptQueryObject>::run);
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypt32::<CryptQueryObject>g____PInvoke|103_0", nullptr,
                                   NativeCall<::CryptQueryObject>::run);
}
} // namespace leanclr::pinvokes
#endif
