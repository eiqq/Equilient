#pragma once
// 맥의 빌드에서만: 해시와 RSA 서명에 쓰는 CNG 의 이름들 (몸통은 src/mac/wincrypt.cpp). AES 는 src/mac/crypto.cpp 에 따로 있다
#include <windows.h>
using BCRYPT_ALG_HANDLE = std::intptr_t;
using BCRYPT_KEY_HANDLE = void*;
constexpr BCRYPT_ALG_HANDLE BCRYPT_MD5_ALG_HANDLE = 0, BCRYPT_SHA1_ALG_HANDLE = 1, BCRYPT_SHA256_ALG_HANDLE = 2, BCRYPT_RSA_ALG_HANDLE = 9;
constexpr const wchar_t *BCRYPT_SHA1_ALGORITHM = L"SHA1", *BCRYPT_SHA256_ALGORITHM = L"SHA256", *BCRYPT_RSAFULLPRIVATE_BLOB = L"RSAFULLPRIVATEBLOB", *BCRYPT_RSAPRIVATE_BLOB = L"RSAPRIVATEBLOB";
constexpr ULONG BCRYPT_PAD_PKCS1 = 2, BCRYPT_RSAFULLPRIVATE_MAGIC = 0x33415352;
struct BCRYPT_PKCS1_PADDING_INFO { const wchar_t* pszAlgId; };
struct BCRYPT_RSAKEY_BLOB { ULONG Magic, BitLength; };  // 여기서는 바로 뒤에 PKCS#1 이 그대로 있다
NTSTATUS BCryptHash(BCRYPT_ALG_HANDLE kind, PUCHAR, ULONG, PUCHAR in, ULONG n, PUCHAR out, ULONG size);
NTSTATUS BCryptImportKeyPair(BCRYPT_ALG_HANDLE, BCRYPT_KEY_HANDLE, const wchar_t*, BCRYPT_KEY_HANDLE* out, PUCHAR blob, ULONG n, ULONG);
NTSTATUS BCryptSignHash(BCRYPT_KEY_HANDLE key, void* padding, PUCHAR hash, ULONG n, PUCHAR out, ULONG size, ULONG* done, ULONG);
NTSTATUS BCryptVerifySignature(BCRYPT_KEY_HANDLE key, void* padding, PUCHAR hash, ULONG n, PUCHAR signature, ULONG size, ULONG);
NTSTATUS BCryptDestroyKey(BCRYPT_KEY_HANDLE key);
