/********************************************************************\
 * gnc-cloud-secrets.cpp -- Keeps secrets in the system's credential *
 * storage.                                                         *
 *                                                                  *
 * Copyright (C) 2026 the gnucash-shunk-ext authors                 *
 *                                                                  *
 * This program is free software; you can redistribute it and/or    *
 * modify it under the terms of the GNU General Public License as   *
 * published by the Free Software Foundation; either version 2 of   *
 * the License, or (at your option) any later version.              *
 *                                                                  *
 * This program is distributed in the hope that it will be useful,  *
 * but WITHOUT ANY WARRANTY; without even the implied warranty of   *
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the    *
 * GNU General Public License for more details.                     *
 *                                                                  *
 * You should have received a copy of the GNU General Public License*
 * along with this program; if not, see                             *
 * <https://www.gnu.org/licenses/>                                  *
\********************************************************************/


#include <config.h>

#include "gnc-cloud-secrets.hpp"

#include <memory>

#include <glib.h>

#if defined (_WIN32)
#include <windows.h>
#include <wincred.h>
#elif defined (__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#elif defined (HAVE_LIBSECRET)
#include <libsecret/secret.h>
#endif

namespace gnc::cloud::secrets
{

namespace
{

/* Shown by the system's own tools, so that the user can tell what these are. */
constexpr const char* label = "GnuCash cloud saving";

} // namespace

#if defined (_WIN32)

namespace
{

std::unique_ptr<gunichar2, decltype (&g_free)>
target (const std::string& name)
{
    auto text = std::string {label} + ": " + name;
    return {g_utf8_to_utf16 (text.c_str (), -1, nullptr, nullptr, nullptr), g_free};
}

[[noreturn]] void
fail (const char* what)
{
    throw SecretsError {std::string {"Credential Manager couldn't "} + what + " (error " +
                        std::to_string (GetLastError ()) + ")"};
}

} // namespace

void
store (const std::string& name, const std::string& secret)
{
    auto name16 = target (name);
    CREDENTIALW credential {};
    credential.Type = CRED_TYPE_GENERIC;
    credential.TargetName = reinterpret_cast<LPWSTR> (name16.get ());
    credential.CredentialBlobSize = secret.size ();
    credential.CredentialBlob = reinterpret_cast<LPBYTE> (const_cast<char*> (secret.data ()));
    credential.Persist = CRED_PERSIST_LOCAL_MACHINE;
    credential.UserName = const_cast<LPWSTR> (L"GnuCash");
    if (!CredWriteW (&credential, 0))
        fail ("store the secret");
}

std::optional<std::string>
find (const std::string& name)
{
    PCREDENTIALW credential = nullptr;
    if (!CredReadW (reinterpret_cast<LPCWSTR> (target (name).get ()), CRED_TYPE_GENERIC, 0,
                    &credential))
    {
        if (GetLastError () == ERROR_NOT_FOUND)
            return std::nullopt;
        fail ("read the secret");
    }
    std::string result {reinterpret_cast<const char*> (credential->CredentialBlob),
                        credential->CredentialBlobSize};
    SecureZeroMemory (credential->CredentialBlob, credential->CredentialBlobSize);
    CredFree (credential);
    return result;
}

void
remove (const std::string& name)
{
    if (!CredDeleteW (reinterpret_cast<LPCWSTR> (target (name).get ()), CRED_TYPE_GENERIC, 0) &&
        GetLastError () != ERROR_NOT_FOUND)
        fail ("remove the secret");
}

#elif defined (__APPLE__)

namespace
{

struct Release
{
    void operator() (CFTypeRef object) const { if (object) CFRelease (object); }
};
template <typename T> using Owned = std::unique_ptr<std::remove_pointer_t<T>, Release>;

Owned<CFStringRef>
cf_string (const std::string& text)
{
    return Owned<CFStringRef> {CFStringCreateWithCString (nullptr, text.c_str (), kCFStringEncodingUTF8)};
}

/* The query that identifies one secret. */
Owned<CFMutableDictionaryRef>
query (const std::string& name)
{
    Owned<CFMutableDictionaryRef> result {CFDictionaryCreateMutable
        (nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks)};
    CFDictionarySetValue (result.get (), kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue (result.get (), kSecAttrService, cf_string (label).get ());
    CFDictionarySetValue (result.get (), kSecAttrAccount, cf_string (name).get ());
    return result;
}

void
check (OSStatus status, const char* what)
{
    if (status == errSecSuccess)
        return;
    throw SecretsError {std::string {"Keychain couldn't "} + what + " (error " +
                        std::to_string (status) + ")"};
}

} // namespace

void
store (const std::string& name, const std::string& secret)
{
    Owned<CFDataRef> data {CFDataCreate (nullptr, reinterpret_cast<const UInt8*> (secret.data ()),
                                         secret.size ())};
    auto existing = query (name);
    Owned<CFMutableDictionaryRef> change {CFDictionaryCreateMutable
        (nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks)};
    CFDictionarySetValue (change.get (), kSecValueData, data.get ());
    auto status = SecItemUpdate (existing.get (), change.get ());
    if (status == errSecItemNotFound)
    {
        CFDictionarySetValue (existing.get (), kSecValueData, data.get ());
        CFDictionarySetValue (existing.get (), kSecAttrLabel, cf_string (label).get ());
        status = SecItemAdd (existing.get (), nullptr);
    }
    check (status, "store the secret");
}

std::optional<std::string>
find (const std::string& name)
{
    auto search = query (name);
    CFDictionarySetValue (search.get (), kSecReturnData, kCFBooleanTrue);
    CFDictionarySetValue (search.get (), kSecMatchLimit, kSecMatchLimitOne);
    CFTypeRef found = nullptr;
    auto status = SecItemCopyMatching (search.get (), &found);
    if (status == errSecItemNotFound)
        return std::nullopt;
    check (status, "read the secret");
    Owned<CFDataRef> data {static_cast<CFDataRef> (found)};
    return std::string {reinterpret_cast<const char*> (CFDataGetBytePtr (data.get ())),
                        static_cast<size_t> (CFDataGetLength (data.get ()))};
}

void
remove (const std::string& name)
{
    auto status = SecItemDelete (query (name).get ());
    if (status != errSecItemNotFound)
        check (status, "remove the secret");
}

#elif defined (HAVE_LIBSECRET)

namespace
{

const SecretSchema*
schema ()
{
    static const SecretSchema result {"org.gnucash.cloud", SECRET_SCHEMA_NONE,
                                      {{"name", SECRET_SCHEMA_ATTRIBUTE_STRING}, {nullptr, {}}}};
    return &result;
}

void
check (GError* error, const char* what)
{
    if (!error)
        return;
    std::string message = std::string {"The Secret Service couldn't "} + what + ": " + error->message;
    g_error_free (error);
    throw SecretsError {message};
}

} // namespace

void
store (const std::string& name, const std::string& secret)
{
    GError* error = nullptr;
    secret_password_store_sync (schema (), SECRET_COLLECTION_DEFAULT, label, secret.c_str (),
                                nullptr, &error, "name", name.c_str (), nullptr);
    check (error, "store the secret");
}

std::optional<std::string>
find (const std::string& name)
{
    GError* error = nullptr;
    auto found = secret_password_lookup_sync (schema (), nullptr, &error, "name", name.c_str (), nullptr);
    check (error, "read the secret");
    if (!found)
        return std::nullopt;
    std::string result {found};
    secret_password_free (found);
    return result;
}

void
remove (const std::string& name)
{
    GError* error = nullptr;
    secret_password_clear_sync (schema (), nullptr, &error, "name", name.c_str (), nullptr);
    check (error, "remove the secret");
}

#else

/* Without credential storage, secrets aren't kept at all, rather than in a file. */
static constexpr const char* none = "This system has no credential storage that GnuCash can use";

void store (const std::string&, const std::string&) { throw SecretsError {none}; }
std::optional<std::string> find (const std::string&) { throw SecretsError {none}; }
void remove (const std::string&) { throw SecretsError {none}; }

#endif

} // namespace gnc::cloud::secrets
