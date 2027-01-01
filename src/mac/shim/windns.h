#pragma once
// 맥의 빌드에서만: SRV 하나를 묻는 것 (몸통은 src/mac/win.cpp)
#include <winsock2.h>
constexpr WORD DNS_TYPE_SRV = 33;
constexpr DWORD DNS_QUERY_STANDARD = 0;
struct DNS_RECORDA { DNS_RECORDA* pNext; WORD wType; struct { struct { const char* pNameTarget; WORD wPriority, wWeight, wPort; } SRV; } Data; char name[1025]; };
using PDNS_RECORDA = DNS_RECORDA*;
enum DNS_FREE_TYPE { DnsFreeRecordList = 1 };
int DnsQuery_A(const char* name, WORD type, DWORD, void*, PDNS_RECORDA* out, void*);
void DnsFree(void* list, DNS_FREE_TYPE);
inline int InetPtonA(int family, const char* text, void* out) { return inet_pton(family, text, out); }
