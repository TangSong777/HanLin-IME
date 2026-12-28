#pragma once

#include "Transport.h"
#include <sddl.h>
#include <algorithm>

namespace hanlin::wire {

constexpr size_t kMaxPacket = 64 * 1024;
// Existing version-2 clients leave argument 5 zero and still get 32-bit lengths.
constexpr int32_t kCompactLengths = 1;
// Optional second transaction for the caret immediately after a composing key.
// An older host replies without the offer, so both ends retain one-shot support.
constexpr int32_t kOfferPlacement = 2;
constexpr int32_t kOfferSnapshot = 4;
inline std::wstring Endpoint(const std::wstring& sid, uint32_t version = kProtocolVersion) {
  DWORD session = 0;
  if (sid.empty() || !ProcessIdToSessionId(GetCurrentProcessId(), &session))
    return {};
  return L"\\\\.\\pipe\\HanLinIme." + std::to_wstring(version) + L"." +
      std::to_wstring(session) + L"." + sid;
}

struct ResponseHeader {
  uint32_t version;
  uint32_t flags;
  uint64_t session;
  uint32_t caret;
  uint32_t page;
  uint32_t selection;
  uint32_t candidate_count;
  uint32_t menu_revision;
  uint32_t encoding;
};

static_assert(sizeof(Request) == 48 && sizeof(ResponseHeader) == 40);
static_assert(sizeof(wchar_t) == 2);
static_assert(kMaxPacket / sizeof(wchar_t) <= UINT16_MAX);

enum StateFlag : uint32_t {
  Handled = 1 << 0,
  Ascii = 1 << 1,
  Composing = 1 << 2,
  LastPage = 1 << 3,
  InlinePreedit = 1 << 4,
  HasCaret = 1 << 5,
  PlacementAvailable = 1 << 6,
  SnapshotAvailable = 1 << 7,
};

// The event is a readiness hint only. The pipe transaction still validates the reply.
inline HANDLE TransportReady(const std::wstring& sid, bool publisher) {
  if (sid.empty()) return nullptr;
  const auto name = L"Local\\HanLinTransportReady." + sid;
  if (!publisher) {
    if (auto existing = OpenEventW(SYNCHRONIZE, FALSE, name.c_str())) return existing;
  }
  const auto acl = L"D:P(A;;GA;;;SY)(A;;GA;;;" + sid +
      L")(A;;0x100000;;;AC)(A;;0x100000;;;S-1-15-2-2)S:(ML;;NW;;;LW)";
  PSECURITY_DESCRIPTOR descriptor = nullptr;
  if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(acl.c_str(), SDDL_REVISION_1,
                                                            &descriptor, nullptr)) return nullptr;
  SECURITY_ATTRIBUTES attributes{sizeof(attributes), descriptor, FALSE};
  HANDLE event = CreateEventExW(&attributes, name.c_str(), CREATE_EVENT_MANUAL_RESET,
      SYNCHRONIZE | (publisher ? EVENT_MODIFY_STATE : 0));
  LocalFree(descriptor);
  return event;
}

inline void CancelIo(HANDLE pipe, OVERLAPPED& operation) {
  CancelIoEx(pipe, &operation);
  DWORD ignored = 0;
  GetOverlappedResult(pipe, &operation, &ignored, TRUE);
}

}  // namespace hanlin::wire
