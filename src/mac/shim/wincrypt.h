#pragma once
// 맥의 빌드에서만: base64, 열쇠의 겉 벗기기, 이 사람만 풀 수 있게 잠그기(키체인의 열쇠로). 몸통은 src/mac/wincrypt.cpp
#include <bcrypt.h>
using LPCSTR = const char*;
struct DATA_BLOB { DWORD cbData; BYTE* pbData; };
struct CRYPT_ALGORITHM_IDENTIFIER { const char* pszObjId; };
struct CERT_PUBLIC_KEY_INFO { CRYPT_ALGORITHM_IDENTIFIER Algorithm; DATA_BLOB PublicKey; };
struct CRYPT_PRIVATE_KEY_INFO { DWORD Version; CRYPT_ALGORITHM_IDENTIFIER Algorithm; DATA_BLOB PrivateKey; };
constexpr const char *X509_PUBLIC_KEY_INFO = "public", *PKCS_PRIVATE_KEY_INFO = "pkcs8", *CNG_RSA_PRIVATE_KEY_BLOB = "pkcs1", *szOID_RSA_RSA = "1.2.840.113549.1.1.1";
constexpr DWORD X509_ASN_ENCODING = 1, CRYPT_DECODE_ALLOC_FLAG = 0x8000, CRYPT_STRING_BASE64 = 1, CRYPT_STRING_BASE64_ANY = 6, CRYPT_STRING_STRICT = 0x20000000, CRYPT_STRING_NOCRLF = 0x40000000, CRYPTPROTECT_UI_FORBIDDEN = 1,
                CRYPTPROTECTMEMORY_BLOCK_SIZE = 16, CRYPTPROTECTMEMORY_SAME_PROCESS = 0, MAXDWORD = 0xffffffff;
BOOL CryptDecodeObjectEx(DWORD, LPCSTR type, const BYTE* in, DWORD n, DWORD, void*, void* out, DWORD* size);
BOOL CryptImportPublicKeyInfoEx2(DWORD, CERT_PUBLIC_KEY_INFO* info, DWORD, void*, BCRYPT_KEY_HANDLE* out);
BOOL CryptStringToBinaryA(const char* in, DWORD n, DWORD flags, BYTE* out, DWORD* size, DWORD*, DWORD*);
BOOL CryptBinaryToStringA(const BYTE* in, DWORD n, DWORD flags, char* out, DWORD* size);
BOOL CryptProtectData(DATA_BLOB* in, const wchar_t*, DATA_BLOB*, void*, void*, DWORD, DATA_BLOB* out);
BOOL CryptUnprotectData(DATA_BLOB* in, wchar_t**, DATA_BLOB*, void*, void*, DWORD, DATA_BLOB* out);
inline BOOL CryptProtectMemory(void*, DWORD, DWORD) { return TRUE; }  // 프로그램 안의 기억을 한 번 더 가리는 것은 맥에 없다
inline BOOL CryptUnprotectMemory(void*, DWORD, DWORD) { return TRUE; }
