// The scheduler's utilization clamp (uClamp, Linux 5.3 and up, backported to
// some vendor kernels of 4.14 and 4.19) as one thread is asked for it: the
// bytes sched_setattr takes, without the system call, so that the layout and the
// flags are checked on the PC (tests/adreno_class_test.cpp). android::perf::
// ApplyUclamp makes the call.
//
// What the call may change is only the clamp. The game thread has been given
// its priority (RaiseThreadPriority, nice -8) and its cores by the time it is
// asked, and sched_setattr takes the policy and the nice value from the
// structure it is given unless it is told to keep them: a structure with only
// the clamp flags would put the thread back to SCHED_OTHER, nice 0, which is
// what the first version of this did (kernel/sched/core.c, __setscheduler:
// "if (attr->sched_flags & SCHED_FLAG_KEEP_PARAMS) return;" before the nice
// value is read). SCHED_FLAG_KEEP_POLICY and SCHED_FLAG_KEEP_PARAMS keep both.
#pragma once

#include <cstddef>
#include <cstdint>

namespace android::uclamp
{
    // struct sched_attr, include/uapi/linux/sched/types.h, the SCHED_ATTR_SIZE_VER1
    // form that has the utilization hints. The field order and widths are the
    // kernel's ABI and must not be rearranged.
    struct SchedAttr
    {
        uint32_t size;       // 0   SCHED_ATTR_SIZE_VER1, 56
        uint32_t policy;     // 4   sched_policy (ignored with KEEP_POLICY)
        uint64_t flags;      // 8   sched_flags
        int32_t nice;        // 16  sched_nice (ignored with KEEP_PARAMS)
        uint32_t priority;   // 20  sched_priority (ignored with KEEP_PARAMS)
        uint64_t runtime;    // 24  SCHED_DEADLINE only
        uint64_t deadline;   // 32  SCHED_DEADLINE only
        uint64_t period;     // 40  SCHED_DEADLINE only
        uint32_t utilMin;    // 48  sched_util_min, 0..1024
        uint32_t utilMax;    // 52  sched_util_max, 0..1024
    };
    static_assert(sizeof(SchedAttr) == 56, "SCHED_ATTR_SIZE_VER1");
    static_assert(offsetof(SchedAttr, flags) == 8 && offsetof(SchedAttr, nice) == 16 &&
                      offsetof(SchedAttr, runtime) == 24 && offsetof(SchedAttr, utilMin) == 48 &&
                      offsetof(SchedAttr, utilMax) == 52,
                  "the kernel's field offsets");

    // include/uapi/linux/sched.h.
    inline constexpr uint64_t kKeepPolicy = 0x08;      // SCHED_FLAG_KEEP_POLICY
    inline constexpr uint64_t kKeepParams = 0x10;      // SCHED_FLAG_KEEP_PARAMS
    inline constexpr uint64_t kUtilClampMin = 0x20;    // SCHED_FLAG_UTIL_CLAMP_MIN
    inline constexpr uint64_t kUtilClampMax = 0x40;    // SCHED_FLAG_UTIL_CLAMP_MAX
    inline constexpr uint32_t kCapacityScale = 1024;   // SCHED_CAPACITY_SCALE: 100%

    // The clamp of [minPercent, maxPercent] of the fastest core's capacity, each
    // of 0 to 100 (more is 100), for the calling thread: the clamp alone.
    inline SchedAttr Make(uint32_t minPercent, uint32_t maxPercent)
    {
        SchedAttr attr = {};
        attr.size = uint32_t(sizeof attr);
        attr.flags = kKeepPolicy | kKeepParams | kUtilClampMin | kUtilClampMax;
        attr.utilMin = (minPercent > 100 ? 100 : minPercent) * kCapacityScale / 100;
        attr.utilMax = (maxPercent > 100 ? 100 : maxPercent) * kCapacityScale / 100;
        return attr;
    }
}
