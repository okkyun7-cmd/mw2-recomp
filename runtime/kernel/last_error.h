#pragma once
// The calling thread's last error. The console keeps it in the thread's own
// KTHREAD, and the title's SetLastError and GetLastError -- the XDK's, linked
// into the executable -- write and read it there in place: KPCR.CurrentThread
// at r13 + 256, the error 352 bytes into that. So a call the system finishes
// for the title can only hand it a last error by storing this word.
//
// One call has to: a request sent to XAM without an overlapped block
// (XMsgStartIORequest). The XDK's XSessionCreate, XSessionDelete,
// XUserSetContext and the rest end in it, and each reads GetLastError() right
// after and takes anything but zero for "the request failed"
// (ERROR_FUNCTION_FAILED). Left alone, the word holds whatever the thread's
// last failed call put there, and a session the runtime had just made was
// reported to the title as not made: a first System Link join after a fresh
// install, on a phone, was "Unable to join game session".
#include "kernel.h"
#include "../diagnostics.h"
#include "../guest.h"
#include "../log.h"

#include <cstdint>
#include <cstdio>
#include <string>

namespace kernel
{
    constexpr uint32_t kPcrCurrentThread = 256;   // KPCR.CurrentThread
    constexpr uint32_t kThreadLastError = 352;    // KTHREAD.LastWin32ErrorCode

    // The calling thread's KTHREAD; zero for a context no guest thread owns
    // (r13 unset).
    inline uint32_t CallingThread(const PPCContext& ctx)
    {
        const uint32_t pcr = ctx.r13.u32;
        return pcr ? uint32_t(*GuestPtr<be32>(pcr + kPcrCurrentThread)) : 0;
    }

    inline be32* LastErrorField(const PPCContext& ctx)
    {
        const uint32_t thread = CallingThread(ctx);
        return thread ? GuestPtr<be32>(thread + kThreadLastError) : nullptr;
    }

    inline uint32_t LastError(const PPCContext& ctx)
    {
        const be32* field = LastErrorField(ctx);
        return field ? uint32_t(*field) : 0;
    }

    // MW2_TRACE_LAST_ERROR=1: where a thread's last error comes from and who
    // reads it. Each failed NT call the title turns into one
    // (RtlNtStatusToDosError), each request to XAM that leaves one, and, at
    // the calls that note it (NoteLastError), each change the title made
    // itself since the thread's note before: its SetLastError is its own code
    // and passes no call of the runtime's.
    inline bool TraceLastError()
    {
        static const bool on = diag::Flag("MW2_TRACE_LAST_ERROR");
        return on;
    }

    // What the trace last saw of this thread's last error, and at which call.
    struct LastErrorSeen
    {
        uint32_t error = 0;
        const char* at = "its start";
    };
    inline LastErrorSeen& SeenLastError()
    {
        thread_local LastErrorSeen seen;
        return seen;
    }

    inline void SetLastError(const PPCContext& ctx, uint32_t error)
    {
        be32* field = LastErrorField(ctx);
        if (!field) return;
        *field = error;
        if (TraceLastError()) SeenLastError().error = error;
    }

    // The guest functions a call came through, nearest first: the address it
    // returns to, then what each frame above saved (the back chain is at
    // 0(r1), a function's return address 8 bytes below its caller's frame).
    // A back chain is followed only while it looks like a stack's: the next
    // frame is 16-byte aligned and not far above this one. A routine the
    // runtime calls itself (CallGuest: an APC, a callback) starts on a frame
    // it made up, 0x400 under its caller's, and the chain from there leads
    // into whatever the stack held before; World at War's zombies level read
    // a word there that was no address of the guest's, and the trace ended
    // the run in a fault.
    constexpr uint32_t kMaxFrameSize = 0x10000;
    inline std::string GuestCallers(const PPCContext& ctx, int levels = 4)
    {
        char text[16];
        std::snprintf(text, sizeof text, "%08X", uint32_t(ctx.lr));
        std::string callers = text;
        uint32_t frame = ctx.r1.u32;
        for (int level = 0; level < levels && frame; level++)
        {
            const uint32_t caller = uint32_t(*GuestPtr<be32>(frame));
            if (caller <= frame || caller - frame > kMaxFrameSize || (caller & 15)) break;
            std::snprintf(text, sizeof text, " < %08X", uint32_t(*GuestPtr<be32>(caller - 8)));
            callers += text;
            frame = caller;
        }
        return callers;
    }

    // The thread's id, as ExCreateThread's line of the log gives it (the
    // title's first thread is 1).
    inline uint32_t LastErrorThread(const PPCContext& ctx)
    {
        constexpr uint32_t kThreadId = 332;   // KTHREAD.ThreadId
        const uint32_t thread = CallingThread(ctx);
        return thread ? uint32_t(*GuestPtr<be32>(thread + kThreadId)) : 0;
    }

    // On the way into a kernel call: says so when the thread's last error is
    // not what it was at the thread's note before.
    inline void NoteLastError(const PPCContext& ctx, const char* call)
    {
        if (!TraceLastError()) return;
        LastErrorSeen& seen = SeenLastError();
        const uint32_t now = LastError(ctx);
        if (now != seen.error)
            LOGI("last-error: thread %u set its last error to %u (%08X) between %s and %s (which is called from %s)",
                 LastErrorThread(ctx), now, now, seen.at, call, GuestCallers(ctx).c_str());
        seen.error = now;
        seen.at = call;
    }
}
