#pragma once

#include <unwind.h>

// Android's C library has backtrace() from Android 13 on, and says so in its own header of this name; the session's record
// names a crash's calls with it on older ones too.
extern "C++" inline int backtrace(void **const calls, int const most) {
  struct walked {
    void **calls;
    int most;
    int count;
  } walk{calls, most, 0};
  _Unwind_Backtrace([](_Unwind_Context *const context, void *const data) -> _Unwind_Reason_Code {
    auto &into{*static_cast<walked *>(data)};
    if(into.count == into.most) return _URC_END_OF_STACK;
    if(auto const call{_Unwind_GetIP(context)}) into.calls[into.count++] = reinterpret_cast<void *>(call);
    return _URC_NO_REASON;
  }, &walk);
  return walk.count;
}
