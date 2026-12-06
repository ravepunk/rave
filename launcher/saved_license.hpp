#pragma once
#include <Windows.h>
#include <wincred.h>
#include <string>
#include <string_view>
#pragma comment(lib, "Advapi32.lib")

namespace saved_license
{
    // Windows Credential Manager encrypts this per Windows account. Copying the
    // executables to another computer does not copy its saved credential.
#ifndef RAVE_LICENSE_CREDENTIAL_TARGET
#define RAVE_LICENSE_CREDENTIAL_TARGET L"rave/license/v1"
#endif
    inline constexpr wchar_t target[] = RAVE_LICENSE_CREDENTIAL_TARGET;

    inline std::string load()
    {
        PCREDENTIALW credential = nullptr;
        if (!CredReadW(target, CRED_TYPE_GENERIC, 0, &credential)) return {};
        std::string key;
        if (credential->CredentialBlobSize > 0 && credential->CredentialBlobSize <= 256)
            key.assign(reinterpret_cast<const char*>(credential->CredentialBlob), credential->CredentialBlobSize);
        if (credential->CredentialBlob && credential->CredentialBlobSize)
            SecureZeroMemory(credential->CredentialBlob, credential->CredentialBlobSize);
        CredFree(credential);
        return key;
    }

    inline bool save(std::string_view key)
    {
        constexpr std::string_view spaces = " \t\r\n\f\v";
        const auto first = key.find_first_not_of(spaces);
        if (first == std::string_view::npos) return false;
        key = key.substr(first, key.find_last_not_of(spaces) - first + 1);
        if (key.size() > 256 || key.find('\0') != std::string_view::npos) return false;
        CREDENTIALW credential{};
        credential.Type = CRED_TYPE_GENERIC;
        credential.TargetName = const_cast<wchar_t*>(target);
        credential.CredentialBlobSize = static_cast<DWORD>(key.size());
        credential.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char*>(key.data()));
        credential.Persist = CRED_PERSIST_LOCAL_MACHINE;
        return CredWriteW(&credential, 0) != FALSE;
    }

    inline void clear() { CredDeleteW(target, CRED_TYPE_GENERIC, 0); }
}
