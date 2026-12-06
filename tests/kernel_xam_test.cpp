// Asset-free test of the XAM imports a title makes on its way to a menu
// (runtime/kernel/xam.cpp): who is signed in at each controller and how it is
// reported, the notification listeners, overlapped completion, the device
// selector, enumerators, XamAlloc, the config settings and where the answer
// to a request without an overlapped block goes. The sign-in screen, the
// online service and the network layer are replaced by small fakes, so the
// test sees only what the kernel side does with them. No game files are involved.
#include "tests/fake_guest.h"
#include "tests/fake_crash.h"
#include "runtime/kernel/last_error.h"
#include "runtime/friends.h"
#include "runtime/online/service.h"
#include "runtime/presence.h"
#include "runtime/signin.h"
#include "runtime/achievements.h"
#include "runtime/kernel/dirty_disc.h"
#include "runtime/kernel/objects.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

PPC_FUNC(__imp__XamNotifyCreateListener);
PPC_FUNC(__imp__XNotifyGetNext);
PPC_FUNC(__imp__XamUserGetSigninState);
PPC_FUNC(__imp__XamUserGetXUID);
PPC_FUNC(__imp__XamUserGetName);
PPC_FUNC(__imp__XamUserGetSigninInfo);
PPC_FUNC(__imp__XamUserCheckPrivilege);
PPC_FUNC(__imp__XamUserAreUsersFriends);
PPC_FUNC(__imp__XamUserCreateStatsEnumerator);
PPC_FUNC(__imp__XamShowSigninUI);
PPC_FUNC(__imp__XamShowFriendsUI);
PPC_FUNC(__imp__XamShowDeviceSelectorUI);
PPC_FUNC(__imp__XamShowMessageBoxUIEx);
PPC_FUNC(__imp__XamShowDirtyDiscErrorUI);
PPC_FUNC(__imp__XamCreateEnumeratorHandle);
PPC_FUNC(__imp__XamGetPrivateEnumStructureFromHandle);
PPC_FUNC(__imp__XamContentCreateEnumerator);
PPC_FUNC(__imp__XamEnumerate);
PPC_FUNC(__imp__XamAlloc);
PPC_FUNC(__imp__XamFree);
PPC_FUNC(__imp__ExGetXConfigSetting);
PPC_FUNC(__imp__XamSessionCreateHandle);
PPC_FUNC(__imp__XamSessionRefObjByHandle);
PPC_FUNC(__imp__XMsgStartIORequest);
PPC_FUNC(__imp__XMsgStartIORequestEx);
PPC_FUNC(__imp__XMsgInProcessCall);

// ---- the fakes xam.cpp is linked against --------------------------------------
namespace
{
    struct FakeService : online::Service
    {
        uint64_t account = 0;
        std::string name;
        bool Start() override { return true; }
        uint64_t LocalId() override { return 1; }
        uint64_t Account() override { return account; }
        std::string LocalName() override { return name; }
        bool Send(uint64_t, uint16_t, uint16_t, const void*, size_t) override { return false; }
        bool Broadcast(uint16_t, uint16_t, const void*, size_t) override { return false; }
        bool Receive(uint16_t, online::Datagram&) override { return false; }
    };

    FakeService g_service;
    bool g_haveService = false, g_live = false;
    signin::Player g_first, g_others[3];
    int g_signinAsked = 0, g_friendsAsked = 0;
}

namespace online
{
    Service* Get() { return g_haveService ? &g_service : nullptr; }
    bool Live() { return g_live; }
    uint64_t Account() { return g_first.id; }
    bool Trace() { return false; }
    // No lobby server here: the title-server enumerator lists nothing.
    namespace demonware
    {
        bool Served() { return false; }
        void NoteLspService(uint32_t) {}
    }
}
namespace signin
{
    Player At(uint32_t user) { return user >= 1 && user <= 3 ? g_others[user - 1] : Player{}; }
    Player First() { return g_first; }
    void Ask() { g_signinAsked++; }
}
namespace friends { void Ask() { g_friendsAsked++; } }
namespace presence { void SetContext(uint32_t, uint32_t, uint32_t) {} }
// The achievement unlock XamUserWriteAchievements reports to; the store and popup are not under test here.
namespace achievements { void Earned(uint32_t, uint32_t) {} }

namespace kernel
{
    const std::filesystem::path& SaveRoot()
    {
        static const std::filesystem::path root = std::filesystem::temp_directory_path() / "mw3-xam-test";
        return root;
    }
    // The content layer's list of the player's map packs (content.cpp): here,
    // as many as the test says, each an XCONTENT_DATA with its type alone.
    uint32_t g_downloaded = 0;
    uint32_t ListDownloadedContent(uint32_t buffer, uint32_t bufferSize, size_t& next)
    {
        uint32_t written = 0;
        for (; next < g_downloaded && (written + 1) * 0x134 <= bufferSize; next++, written++)
        {
            std::memset(GuestPtr<uint8_t>(buffer + written * 0x134), 0xEE, 0x134);
            *GuestPtr<be32>(buffer + written * 0x134 + 4) = 2;
        }
        return written;
    }
    void TitleXnAddr(void* out) { std::memset(out, 0, 36); }
    bool XnAddrPeer(const void*, uint64_t&) { return false; }
    void NoteSessionId(const void*) {}
    void ForgetSessionLags() {}
    void NoteSessionLag(const void*, uint32_t, const uint8_t*, size_t) {}
    void SetXnAddrPeer(void*, uint64_t) {}
    // The dashboard language misc.cpp reads from MW2_LANGUAGE: English.
    uint32_t ConsoleLanguage() { return 1; }
    // Voice chat off: no headset is reported at any controller.
    namespace voice { bool On() { return false; } }
}

using namespace kernel;

namespace
{
    constexpr uint32_t X_ERROR_NO_MORE_FILES = 0x12;
    constexpr uint32_t kNotLoggedOn = 1245, kFunctionFailed = 1627;
    constexpr uint32_t kOut = 0x3000, kOut2 = 0x3040, kBuffer = 0x3100, kOverlapped = 0x3200;

    void Reset()
    {
        g_haveService = false;
        g_live = false;
        g_service.account = 0;
        g_service.name.clear();
        g_first = { true, 0x00AABBCCDDEEull, "Profile" };
        for (auto& p : g_others) p = {};
    }

    uint32_t Call(PPCFunc* f, uint64_t r3 = 0, uint64_t r4 = 0, uint64_t r5 = 0, uint64_t r6 = 0,
                  uint64_t r7 = 0, uint64_t r8 = 0, uint64_t r9 = 0, uint64_t r10 = 0)
    {
        PPCContext ctx;
        ctx.r3.u64 = r3; ctx.r4.u64 = r4; ctx.r5.u64 = r5; ctx.r6.u64 = r6;
        ctx.r7.u64 = r7; ctx.r8.u64 = r8; ctx.r9.u64 = r9; ctx.r10.u64 = r10;
        f(ctx, guest::Base());
        return uint32_t(ctx.r3.u64);
    }

    void Clear(uint32_t at, uint32_t bytes) { std::memset(guest::Base() + at, 0, bytes); }

    // ---- who is signed in -----------------------------------------------------------
    void SigninState()
    {
        Reset();
        // The first controller is always a player: local without a service, Live with one that carries lobbies.
        assert(Call(__imp__XamUserGetSigninState, 0) == 1);
        g_live = true;
        assert(Call(__imp__XamUserGetSigninState, 0) == 2);
        g_live = false;

        // The others are whoever the sign-in screen put there: local, never Live.
        assert(Call(__imp__XamUserGetSigninState, 1) == 0);
        g_others[0] = { true, 0x111, "Second" };
        assert(Call(__imp__XamUserGetSigninState, 1) == 1);
        g_live = true;
        assert(Call(__imp__XamUserGetSigninState, 1) == 1);
        g_live = false;
        assert(Call(__imp__XamUserGetSigninState, 2) == 0 && Call(__imp__XamUserGetSigninState, 7) == 0);
    }

    void Xuids()
    {
        Reset();
        // The first player's XUID is the offline prefix over the profile's 48 bits.
        Clear(kOut, 8);
        assert(Call(__imp__XamUserGetXUID, 0, 1, kOut) == X_ERROR_SUCCESS);
        assert(uint64_t(*GuestPtr<be64>(kOut)) == 0xE000'00AA'BBCC'DDEEull);

        // With a service, its account number is the identity, cut to 48 bits.
        g_haveService = true;
        g_service.account = 0x1234'5678'9ABC'DEF0ull;
        assert(Call(__imp__XamUserGetXUID, 0, 1, kOut) == X_ERROR_SUCCESS);
        assert(uint64_t(*GuestPtr<be64>(kOut)) == 0xE000'5678'9ABC'DEF0ull);

        // On Live, the masks 2 and 4 ask for the online XUID; 1 still gets the offline one.
        g_live = true;
        assert(Call(__imp__XamUserGetXUID, 0, 1, kOut) == X_ERROR_SUCCESS);
        assert(uint64_t(*GuestPtr<be64>(kOut)) == 0xE000'5678'9ABC'DEF0ull);
        for (uint32_t mask : { 2u, 4u, 6u })
        {
            assert(Call(__imp__XamUserGetXUID, 0, mask, kOut) == X_ERROR_SUCCESS);
            assert(uint64_t(*GuestPtr<be64>(kOut)) == 0x0009'5678'9ABC'DEF0ull);
        }

        // Another controller's player is a local profile with its own offline XUID.
        g_others[1] = { true, 0xABCDEFull, "Third" };
        assert(Call(__imp__XamUserGetXUID, 2, 6, kOut) == X_ERROR_SUCCESS);
        assert(uint64_t(*GuestPtr<be64>(kOut)) == 0xE000'0000'00AB'CDEFull);

        // Nobody there: the error, and nothing written.
        Clear(kOut, 8);
        assert(Call(__imp__XamUserGetXUID, 3, 1, kOut) == X_ERROR_NO_SUCH_USER);
        assert(uint64_t(*GuestPtr<be64>(kOut)) == 0);
        assert(Call(__imp__XamUserGetXUID, 0, 1, 0) == X_ERROR_SUCCESS);   // no out pointer is fine
    }

    void Names()
    {
        Reset();
        Clear(kBuffer, 64);
        assert(Call(__imp__XamUserGetName, 0, kBuffer, 16) == X_ERROR_SUCCESS);
        assert(std::strcmp(GuestPtr<char>(kBuffer), "Profile") == 0);

        // The service's name wins, and a gamertag is at most 15 characters.
        g_haveService = true;
        g_service.name = "AVeryLongSteamName";
        assert(Call(__imp__XamUserGetName, 0, kBuffer, 32) == X_ERROR_SUCCESS);
        assert(std::strcmp(GuestPtr<char>(kBuffer), "AVeryLongSteamN") == 0);
        g_service.name.clear();                      // empty: back to the profile's
        assert(Call(__imp__XamUserGetName, 0, kBuffer, 32) == X_ERROR_SUCCESS);
        assert(std::strcmp(GuestPtr<char>(kBuffer), "Profile") == 0);

        // The buffer's size is respected, always with a terminator.
        std::memset(guest::Base() + kBuffer, 0xEE, 16);
        assert(Call(__imp__XamUserGetName, 0, kBuffer, 4) == X_ERROR_SUCCESS);
        assert(std::memcmp(GuestPtr<char>(kBuffer), "Pro\0", 4) == 0 && *GuestPtr<uint8_t>(kBuffer + 4) == 0xEE);
        std::memset(guest::Base() + kBuffer, 0xEE, 16);
        assert(Call(__imp__XamUserGetName, 0, kBuffer, 0) == X_ERROR_SUCCESS);
        assert(*GuestPtr<uint8_t>(kBuffer) == 0 && *GuestPtr<uint8_t>(kBuffer + 1) == 0xEE);

        assert(Call(__imp__XamUserGetName, 1, kBuffer, 16) == X_ERROR_NO_SUCH_USER);
        g_others[0] = { true, 5, "Second" };
        assert(Call(__imp__XamUserGetName, 1, kBuffer, 16) == X_ERROR_SUCCESS);
        assert(std::strcmp(GuestPtr<char>(kBuffer), "Second") == 0);
    }

    void SigninInfo()
    {
        Reset();
        // XUSER_SIGNIN_INFO { xuid, flags, state, guest, sponsor, name[16] }
        Clear(kBuffer, 64);
        assert(Call(__imp__XamUserGetSigninInfo, 0, 0, kBuffer) == X_ERROR_SUCCESS);
        assert(uint64_t(*GuestPtr<be64>(kBuffer)) == 0xE000'00AA'BBCC'DDEEull);
        assert(uint32_t(*GuestPtr<be32>(kBuffer + 8)) == 0);       // not on Live
        assert(uint32_t(*GuestPtr<be32>(kBuffer + 12)) == 1);      // signed in locally
        assert(std::strcmp(GuestPtr<char>(kBuffer + 24), "Profile") == 0);

        g_haveService = true;
        g_service.account = 0x42;
        g_live = true;
        assert(Call(__imp__XamUserGetSigninInfo, 0, 0, kBuffer) == X_ERROR_SUCCESS);
        assert(uint64_t(*GuestPtr<be64>(kBuffer)) == 0x0009'0000'0000'0042ull);   // Live names by the online XUID
        assert(uint32_t(*GuestPtr<be32>(kBuffer + 8)) == 1 && uint32_t(*GuestPtr<be32>(kBuffer + 12)) == 2);
        assert(Call(__imp__XamUserGetSigninInfo, 0, 2, kBuffer) == X_ERROR_SUCCESS);   // 2: offline only
        assert(uint64_t(*GuestPtr<be64>(kBuffer)) == 0xE000'0000'0000'0042ull);

        assert(Call(__imp__XamUserGetSigninInfo, 2, 0, kBuffer) == X_ERROR_NO_SUCH_USER);
    }

    void Privileges()
    {
        Reset();
        // A profile that is not on Live is not logged on, which the title learns from what it was refused.
        Clear(kOut, 4);
        assert(Call(__imp__XamUserCheckPrivilege, 0, 0x0B, kOut) == kNotLoggedOn);
        assert(uint32_t(*GuestPtr<be32>(kOut)) == 0);

        // On Live the player has them all.
        g_live = true;
        assert(Call(__imp__XamUserCheckPrivilege, 0, 0x0B, kOut) == X_ERROR_SUCCESS);
        assert(uint32_t(*GuestPtr<be32>(kOut)) == 1);

        // Any local profile at any controller makes "anybody" not logged on.
        g_others[0] = { true, 9, "Second" };
        assert(Call(__imp__XamUserCheckPrivilege, 0xFF, 0x0B, kOut) == kNotLoggedOn);
        assert(Call(__imp__XamUserCheckPrivilege, 1, 0x0B, kOut) == kNotLoggedOn);
        assert(uint32_t(*GuestPtr<be32>(kOut)) == 0);

        // Friendship and statistics are not carried.
        *GuestPtr<be32>(kOut) = 5;
        assert(Call(__imp__XamUserAreUsersFriends, 0, 1, kOut) == X_ERROR_SUCCESS);
        assert(uint32_t(*GuestPtr<be32>(kOut)) == 0);
        assert(Call(__imp__XamUserCreateStatsEnumerator) == X_ERROR_NOT_FOUND);
    }

    void Screens()
    {
        const int signin = g_signinAsked, friends = g_friendsAsked;
        assert(Call(__imp__XamShowSigninUI, 1, 0) == X_ERROR_SUCCESS && g_signinAsked == signin + 1);
        assert(Call(__imp__XamShowFriendsUI, 0) == X_ERROR_SUCCESS && g_friendsAsked == friends + 1);
        assert(Call(__imp__XamShowMessageBoxUIEx) == X_ERROR_NOT_FOUND);
        // It is reported, not acted on, and the run is not told of a second
        // time when it then ends on an error (kernel/dirty_disc.h).
        dirtydisc::Reset();
        dirtydisc::NoteCutOff("scoutsniper.ff");
        assert(Call(__imp__XamShowDirtyDiscErrorUI) == X_ERROR_SUCCESS);
        assert(!dirtydisc::OnRestart(true));
        dirtydisc::Reset();
    }

    // ---- notifications ------------------------------------------------------------------
    void Notifications()
    {
        Reset();
        constexpr uint32_t kSystem = 0x00000001, kLive = 0x02000001, kFriends = 0x04000001;
        const uint64_t areaSystem = 1ull << 0, areaLive = 1ull << 1, areaFriends = 1ull << 2;

        const uint32_t live = Call(__imp__XamNotifyCreateListener, areaLive, 0);
        const uint32_t friendsOnly = Call(__imp__XamNotifyCreateListener, areaFriends, 0);
        const uint32_t both = Call(__imp__XamNotifyCreateListener, areaLive | areaSystem, 0);
        assert(live && friendsOnly && both && live != friendsOnly);

        auto next = [&](uint32_t handle, uint32_t only = 0, uint32_t* id = nullptr, uint32_t* param = nullptr) {
            *GuestPtr<be32>(kOut) = 0xDEAD; *GuestPtr<be32>(kOut2) = 0xBEEF;
            const uint32_t got = Call(__imp__XNotifyGetNext, handle, only, kOut, kOut2);
            if (id) *id = *GuestPtr<be32>(kOut);
            if (param) *param = *GuestPtr<be32>(kOut2);
            return got;
        };
        uint32_t id = 1, param = 1;

        // Nothing is waiting: no, and the outputs are cleared.
        assert(next(live, 0, &id, &param) == 0 && id == 0 && param == 0);
        assert(next(0xDEADBEEF, 0, &id, &param) == 0 && id == 0);   // not a listener at all

        // A notification goes to every listener of its area, in order, and only those.
        kernel::PostNotification(kLive, 10);
        kernel::PostNotification(kLive, 11);
        kernel::PostNotification(kSystem, 12);
        kernel::PostNotification(kFriends, 13);
        assert(next(live, 0, &id, &param) == 1 && id == kLive && param == 10);
        assert(next(live, 0, &id, &param) == 1 && id == kLive && param == 11);
        assert(next(live) == 0);                                 // the system one is not for it
        assert(next(friendsOnly, 0, &id, &param) == 1 && id == kFriends && param == 13);
        assert(next(friendsOnly) == 0);

        // A listener can ask for one id, leaving the rest queued in order.
        assert(next(both, kSystem, &id, &param) == 1 && id == kSystem && param == 12);
        assert(next(both, kSystem) == 0);
        assert(next(both, 0, &id, &param) == 1 && id == kLive && param == 10);
        assert(next(both, 0, &id, &param) == 1 && id == kLive && param == 11);

        // A listener that has been closed no longer hears anything, and nothing breaks.
        assert(CloseHandle(friendsOnly));
        kernel::PostNotification(kFriends, 14);
        assert(next(friendsOnly) == 0);
        kernel::PostNotification(kLive, 15);
        assert(next(live, 0, &id, &param) == 1 && param == 15);
    }

    void LiveListenersAreToldTheyAreConnected()
    {
        Reset();
        // Signed in to Live, the connection came up before the title was listening, so a
        // new listener of the Live area is told at once. The title then asks for its NAT type.
        g_live = true;
        const uint32_t late = Call(__imp__XamNotifyCreateListener, 1ull << 1, 0);
        *GuestPtr<be32>(kOut) = 0; *GuestPtr<be32>(kOut2) = 0;
        assert(Call(__imp__XNotifyGetNext, late, 0, kOut, kOut2) == 1);
        assert(uint32_t(*GuestPtr<be32>(kOut)) == 0x02000001);                  // XN_LIVE_CONNECTIONCHANGED
        assert(uint32_t(*GuestPtr<be32>(kOut2)) == 0x001510F0);                 // ...connection established
        assert(Call(__imp__XNotifyGetNext, late, 0, kOut, kOut2) == 0);

        // Not for a listener of another area, and not when offline.
        const uint32_t system = Call(__imp__XamNotifyCreateListener, 1ull << 0, 0);
        assert(Call(__imp__XNotifyGetNext, system, 0, kOut, kOut2) == 0);
        g_live = false;
        const uint32_t offline = Call(__imp__XamNotifyCreateListener, 1ull << 1, 0);
        assert(Call(__imp__XNotifyGetNext, offline, 0, kOut, kOut2) == 0);
    }

    // ---- overlapped completion and the device selector -----------------------------------
    struct Overlapped { uint32_t result, length, context, event, routine, routineContext, extended; };
    Overlapped ReadOverlapped()
    {
        auto* o = GuestPtr<be32>(kOverlapped);
        return { o[0], o[1], o[2], o[3], o[4], o[5], o[6] };
    }

    void OverlappedCompletion()
    {
        Clear(kOverlapped, 32);
        auto event = std::make_shared<Event>();
        event->manualReset = true;
        const uint32_t handle = InsertHandle(event);
        *GuestPtr<be32>(kOverlapped + 12) = handle;
        *GuestPtr<be32>(kOverlapped) = X_ERROR_IO_PENDING;

        kernel::CompleteOverlappedEx(kOverlapped, 7, 0x80070012, 99);
        const Overlapped o = ReadOverlapped();
        assert(o.result == 7 && o.length == 99 && o.extended == 0x80070012 && o.event == handle);
        assert(event->signalled);                    // the title waits on the event at +12

        // With no event, or an event that is not one, completion still stores its result.
        event->Reset();
        *GuestPtr<be32>(kOverlapped + 12) = 0;
        kernel::CompleteOverlapped(kOverlapped, X_ERROR_SUCCESS);
        assert(ReadOverlapped().result == 0 && ReadOverlapped().extended == 0 && !event->signalled);
        *GuestPtr<be32>(kOverlapped + 12) = 0xDEADBEEF;
        kernel::CompleteOverlapped(kOverlapped, 5);
        assert(ReadOverlapped().result == 5);
        kernel::CompleteOverlapped(0, 5);            // a null block is ignored
        CloseHandle(handle);
    }

    void DeviceSelector()
    {
        // The title accepts one answer only: "pending", with the choice reported through the
        // overlapped block, the hard disk as the content layer names it.
        Clear(kOverlapped, 32);
        Clear(kOut, 4);
        auto event = std::make_shared<Event>();
        const uint32_t handle = InsertHandle(event);
        *GuestPtr<be32>(kOverlapped + 12) = handle;
        assert(Call(__imp__XamShowDeviceSelectorUI, 0, 1, 0, 0, kOut, kOverlapped) == X_ERROR_IO_PENDING);
        assert(uint32_t(*GuestPtr<be32>(kOut)) == kSaveDeviceId);
        assert(ReadOverlapped().result == X_ERROR_SUCCESS && event->signalled);

        // Without an overlapped block there is nothing to wait on: plain success.
        Clear(kOut, 4);
        assert(Call(__imp__XamShowDeviceSelectorUI, 0, 1, 0, 0, kOut, 0) == X_ERROR_SUCCESS);
        assert(uint32_t(*GuestPtr<be32>(kOut)) == kSaveDeviceId);
        assert(Call(__imp__XamShowDeviceSelectorUI, 0, 1, 0, 0, 0, 0) == X_ERROR_SUCCESS);
        CloseHandle(handle);
    }

    // ---- enumerators --------------------------------------------------------------------------
    void Enumerators()
    {
        // XamCreateEnumeratorHandle gives the title a private block, zeroed, that it reads back by handle.
        std::memset(guest::Base() + 0x900000, 0xAA, 0x400);
        assert(Call(__imp__XamCreateEnumeratorHandle, 0, 0, 0, 0, 0x40, 8, 0, kOut) == X_ERROR_SUCCESS);
        const uint32_t handle = *GuestPtr<be32>(kOut);
        assert(handle);
        assert(Call(__imp__XamGetPrivateEnumStructureFromHandle, handle, kOut2) == X_ERROR_SUCCESS);
        const uint32_t extra = *GuestPtr<be32>(kOut2);
        assert(extra && extra % 16 == 0);
        for (uint32_t i = 0; i < 0x40; i++) assert(*GuestPtr<uint8_t>(extra + i) == 0);

        // Closing it gives the block back.
        const uint32_t again = kernel::AllocateGuest(0x40, 16);
        assert(again != extra);
        kernel::FreeGuest(again);
        assert(CloseHandle(handle));
        assert(kernel::AllocateGuest(0x40, 16) == extra);   // reused, so it was freed
        assert(Call(__imp__XamGetPrivateEnumStructureFromHandle, handle, kOut2) == X_ERROR_INVALID_HANDLE);
        assert(uint32_t(*GuestPtr<be32>(kOut2)) == 0);

        // No private block asked for: a handle with none.
        assert(Call(__imp__XamCreateEnumeratorHandle, 0, 0, 0, 0, 0, 8, 0, kOut) == X_ERROR_SUCCESS);
        const uint32_t plain = *GuestPtr<be32>(kOut);
        assert(Call(__imp__XamGetPrivateEnumStructureFromHandle, plain, kOut2) == X_ERROR_SUCCESS);
        assert(uint32_t(*GuestPtr<be32>(kOut2)) == 0);

        // A content enumerator says how big its buffer must be: 0x134 bytes an item.
        assert(Call(__imp__XamContentCreateEnumerator, 0, 1, 1, 0, 10, kOut, kOut2) == X_ERROR_SUCCESS);
        assert(uint32_t(*GuestPtr<be32>(kOut)) == 10 * 0x134);
        const uint32_t content = *GuestPtr<be32>(kOut2);
        assert(content);

        // There is nothing to list: ERROR_NO_MORE_FILES, immediately or through the overlapped block.
        *GuestPtr<be32>(kBuffer) = 99;
        assert(Call(__imp__XamEnumerate, content, 0, 0, 0, kBuffer, 0) == X_ERROR_NO_MORE_FILES);
        assert(uint32_t(*GuestPtr<be32>(kBuffer)) == 0);
        Clear(kOverlapped, 32);
        assert(Call(__imp__XamEnumerate, content, 0, 0, 0, kBuffer, kOverlapped) == X_ERROR_IO_PENDING);
        assert(ReadOverlapped().result == kFunctionFailed && ReadOverlapped().extended == (0x80070000 | X_ERROR_NO_MORE_FILES));
        assert(Call(__imp__XamEnumerate, 0xDEADBEEF, 0, 0, 0, kBuffer, 0) == X_ERROR_INVALID_HANDLE);

        // Downloadable content (type 2) lists the player's packages: as many as
        // the buffer holds each time, with the entry after the last cleared,
        // then no more.
        kernel::g_downloaded = 3;
        assert(Call(__imp__XamContentCreateEnumerator, 0, 0, 2, 0, 6, kOut, kOut2) == X_ERROR_SUCCESS);
        const uint32_t packs = *GuestPtr<be32>(kOut2);
        std::memset(GuestPtr<uint8_t>(kBuffer), 0x55, 4 * 0x134);
        assert(Call(__imp__XamEnumerate, packs, 0, kBuffer, 2 * 0x134, kOut, 0) == X_ERROR_SUCCESS);
        assert(uint32_t(*GuestPtr<be32>(kOut)) == 2 && uint32_t(*GuestPtr<be32>(kBuffer + 0x134 + 4)) == 2);
        assert(*GuestPtr<uint8_t>(kBuffer + 2 * 0x134) == 0x55);     // no room: nothing past the buffer
        Clear(kOverlapped, 32);
        assert(Call(__imp__XamEnumerate, packs, 0, kBuffer, 4 * 0x134, 0, kOverlapped) == X_ERROR_IO_PENDING);
        assert(ReadOverlapped().result == X_ERROR_SUCCESS && ReadOverlapped().length == 1);
        assert(uint32_t(*GuestPtr<be32>(kBuffer + 4)) == 2 && uint32_t(*GuestPtr<be32>(kBuffer + 0x134 + 4)) == 0);
        assert(Call(__imp__XamEnumerate, packs, 0, kBuffer, 4 * 0x134, kOut, 0) == X_ERROR_NO_MORE_FILES);
        // Saved content (type 1) has none of them.
        assert(Call(__imp__XamEnumerate, content, 0, kBuffer, 4 * 0x134, kOut, 0) == X_ERROR_NO_MORE_FILES);
        kernel::g_downloaded = 0;
        CloseHandle(packs);
        CloseHandle(plain);
        CloseHandle(content);
    }

    void Allocation()
    {
        assert(Call(__imp__XamAlloc, 0, 0x100, kOut) == X_ERROR_SUCCESS);
        const uint32_t block = *GuestPtr<be32>(kOut);
        assert(block && block % 16 == 0);
        assert(Call(__imp__XamFree, block) == X_ERROR_SUCCESS);
        assert(Call(__imp__XamAlloc, 0, 0x100, kOut) == X_ERROR_SUCCESS);   // first-fit may use an earlier hole
        assert(*GuestPtr<be32>(kOut) && *GuestPtr<be32>(kOut) <= block);
        assert(Call(__imp__XamAlloc, 0, 0, kOut) == X_STATUS_NO_MEMORY && uint32_t(*GuestPtr<be32>(kOut)) == 0);
        assert(Call(__imp__XamFree, 0x12345) == X_ERROR_SUCCESS);   // not a block: harmless
    }

    void ConfigSettings()
    {
        // XCONFIG_USER_CATEGORY: language is English, the others zero, each with its own width.
        Clear(kBuffer, 16);
        Clear(kOut, 4);
        assert(Call(__imp__ExGetXConfigSetting, 3, 2, kBuffer, 4, kOut) == X_ERROR_SUCCESS);
        assert(uint32_t(*GuestPtr<be32>(kBuffer)) == 1 && uint16_t(*GuestPtr<be16>(kOut)) == 4);
        assert(Call(__imp__ExGetXConfigSetting, 3, 1, kBuffer, 4, kOut) == X_ERROR_SUCCESS);
        assert(uint16_t(*GuestPtr<be16>(kOut)) == 1);

        // A buffer too small is left alone while the width is still reported.
        *GuestPtr<be32>(kBuffer) = 0x55555555;
        assert(Call(__imp__ExGetXConfigSetting, 3, 2, kBuffer, 2, kOut) == X_ERROR_SUCCESS);
        assert(uint32_t(*GuestPtr<be32>(kBuffer)) == 0x55555555 && uint16_t(*GuestPtr<be16>(kOut)) == 4);

        // Anything else is a zero of the default width.
        *GuestPtr<be32>(kBuffer) = 0x55555555;
        assert(Call(__imp__ExGetXConfigSetting, 9, 9, kBuffer, 4, kOut) == X_ERROR_SUCCESS);
        assert(uint32_t(*GuestPtr<be32>(kBuffer)) == 0 && uint16_t(*GuestPtr<be16>(kOut)) == 4);
        assert(Call(__imp__ExGetXConfigSetting, 3, 2, 0, 0, 0) == X_ERROR_SUCCESS);
    }

    // ---- requests without an overlapped block ------------------------------------------------
    // A guest thread as the kernel lays one out: r13 is its KPCR, which names its KTHREAD 256
    // bytes in, and the thread's last error is 352 bytes into that. The title's GetLastError
    // (the XDK's, linked into it) reads the word in place.
    constexpr uint32_t kPcr = 0x4000, kThread = 0x5000, kLastError = kThread + 352;
    constexpr uint32_t kSessionInfo = 0x3400, kNonce = 0x3440;
    constexpr uint32_t kXgi = 0xFB, kSessionCreate = 0x000B0010, kSessionDelete = 0x000B0011;

    uint32_t CallOnThread(PPCFunc* f, uint64_t r3 = 0, uint64_t r4 = 0, uint64_t r5 = 0, uint64_t r6 = 0, uint64_t r7 = 0)
    {
        PPCContext ctx;
        ctx.r13.u64 = kPcr;
        ctx.r3.u64 = r3; ctx.r4.u64 = r4; ctx.r5.u64 = r5; ctx.r6.u64 = r6; ctx.r7.u64 = r7;
        f(ctx, guest::Base());
        return uint32_t(ctx.r3.u64);
    }

    uint32_t LastErrorLeft() { return *GuestPtr<be32>(kLastError); }
    void LeaveLastError(uint32_t error) { *GuestPtr<be32>(kLastError) = error; }

    void SynchronousRequests()
    {
        Reset();
        Clear(kPcr, 0x200);
        Clear(kThread, 0x200);
        *GuestPtr<be32>(kPcr + 256) = kThread;

        // The helpers find the word, and a context no guest thread owns has none.
        PPCContext thread, nobody;
        thread.r13.u64 = kPcr;
        LeaveLastError(183);
        assert(kernel::LastError(thread) == 183 && kernel::LastError(nobody) == 0);
        kernel::SetLastError(nobody, 5);
        assert(LastErrorLeft() == 183);
        kernel::SetLastError(thread, 5);
        assert(LastErrorLeft() == 5);

        // XSessionCreate, as the XDK sends it: (session object, flags, public slots, private
        // slots, user, XSESSION_INFO out, nonce out), 28 bytes, no overlapped block.
        assert(Call(__imp__XamSessionCreateHandle, kOut) == X_ERROR_SUCCESS);
        const uint32_t handle = *GuestPtr<be32>(kOut);
        assert(Call(__imp__XamSessionRefObjByHandle, handle, kOut2) == X_ERROR_SUCCESS);
        const uint32_t session = *GuestPtr<be32>(kOut2);
        assert(handle && session);
        auto create = [&](uint32_t flags) {
            const uint32_t words[7] = { session, flags, 12, 0, 0, kSessionInfo, kNonce };
            for (int i = 0; i < 7; i++) *GuestPtr<be32>(kBuffer + i * 4) = words[i];
        };

        // The request succeeds, and that is the thread's last error: the XDK reads
        // GetLastError() after it and takes anything but zero for ERROR_FUNCTION_FAILED. What
        // the thread's last failed call had left -- a file that was not there -- is gone.
        create(0);
        LeaveLastError(X_ERROR_FILE_NOT_FOUND);
        assert(CallOnThread(__imp__XMsgStartIORequest, kXgi, kSessionCreate, 0, kBuffer, 28) == X_ERROR_SUCCESS);
        assert(LastErrorLeft() == X_ERROR_SUCCESS);
        // The same through the call with room for the system's own stack.
        LeaveLastError(X_ERROR_ALREADY_EXISTS);
        assert(CallOnThread(__imp__XMsgStartIORequestEx, kXgi, kSessionCreate, 0, kBuffer, 28) == X_ERROR_SUCCESS);
        assert(LastErrorLeft() == X_ERROR_SUCCESS);

        // A request that is refused says why there too: a session that wants Xbox LIVE, for
        // a player who is not signed in to it.
        create(0x02 | 0x04 | 0x08);
        LeaveLastError(X_ERROR_SUCCESS);
        assert(CallOnThread(__imp__XMsgStartIORequest, kXgi, kSessionCreate, 0, kBuffer, 28) == 0x80155209);
        assert(LastErrorLeft() == 0x80155209);

        // With an overlapped block the answer goes into the block, and the thread's last error
        // stays the title's own.
        create(0);
        Clear(kOverlapped, 32);
        *GuestPtr<be32>(kOverlapped) = X_ERROR_IO_PENDING;
        LeaveLastError(X_ERROR_FILE_NOT_FOUND);
        assert(CallOnThread(__imp__XMsgStartIORequest, kXgi, kSessionCreate, kOverlapped, kBuffer, 28) == X_ERROR_IO_PENDING);
        assert(ReadOverlapped().result == X_ERROR_SUCCESS && LastErrorLeft() == X_ERROR_FILE_NOT_FOUND);

        // XMsgInProcessCall answers in its return value, which is what the XDK reads of it.
        *GuestPtr<be32>(kBuffer) = session;
        assert(CallOnThread(__imp__XMsgInProcessCall, kXgi, kSessionDelete, kBuffer, 16) == X_ERROR_SUCCESS);
        assert(LastErrorLeft() == X_ERROR_FILE_NOT_FOUND);

        // A context without a thread block (a host thread's own call) is answered all the same.
        *GuestPtr<be32>(kBuffer) = session;
        assert(Call(__imp__XMsgStartIORequest, kXgi, kSessionDelete, 0, kBuffer, 16) == X_ERROR_SUCCESS);
        assert(LastErrorLeft() == X_ERROR_FILE_NOT_FOUND);

        // The trace's walk up a thread's frames (MW2_TRACE_LAST_ERROR=1) stops where a back
        // chain stops looking like a stack's. A routine the runtime calls itself -- an APC --
        // runs on a frame it made up, and the chain from there leads into stale words.
        constexpr uint32_t kFrame = 0x4800;
        PPCContext walker;
        walker.lr = 0x82000010;
        walker.r1.u64 = kFrame;
        *GuestPtr<be32>(kFrame) = kFrame + 0x80;                  // a frame above, 16-aligned
        *GuestPtr<be32>(kFrame + 0x80 - 8) = 0x82000020;          // what the function in between saved
        *GuestPtr<be32>(kFrame + 0x80) = kFrame + 0x100;          // and one more
        *GuestPtr<be32>(kFrame + 0x100 - 8) = 0x82000030;
        *GuestPtr<be32>(kFrame + 0x100) = 0;
        assert(kernel::GuestCallers(walker) == "82000010 < 82000020 < 82000030");
        assert(kernel::GuestCallers(walker, 1) == "82000010 < 82000020");
        *GuestPtr<be32>(kFrame + 0x80) = 0xFFFFFFF0;              // a stale word past the guest's memory
        assert(kernel::GuestCallers(walker) == "82000010 < 82000020");
        *GuestPtr<be32>(kFrame + 0x80) = kFrame + 0x100000;       // far up
        assert(kernel::GuestCallers(walker) == "82000010 < 82000020");
        *GuestPtr<be32>(kFrame + 0x80) = kFrame + 0x84;           // not 16-aligned
        assert(kernel::GuestCallers(walker) == "82000010 < 82000020");
        *GuestPtr<be32>(kFrame + 0x80) = kFrame;                  // not above
        assert(kernel::GuestCallers(walker) == "82000010 < 82000020");
        CloseHandle(handle);
    }
}

int main()
{
    SigninState();
    Xuids();
    Names();
    SigninInfo();
    Privileges();
    Screens();
    Notifications();
    LiveListenersAreToldTheyAreConnected();
    OverlappedCompletion();
    DeviceSelector();
    Enumerators();
    Allocation();
    ConfigSettings();
    SynchronousRequests();
    std::puts("kernel-xam-test ok");
    std::fflush(stdout);
    return 0;
}
