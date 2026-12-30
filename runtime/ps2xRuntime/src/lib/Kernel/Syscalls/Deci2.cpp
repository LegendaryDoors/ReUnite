// Modified by ReUnite (2026-10-23): Deci2Call rewritten as the retail EE DECI2 Manager. The
// previous body was compiled out in release builds, so the game's printf spun forever in sceTtyWrite.
//
// The model is the retail EE kernel's "EE DECI2 Manager version 0.06" on a console with no DECI2 host: nothing ever
// sets the route to the host ('H') or the IOP ('I'), and no transport events arrive. Read from the scph39001 kernel
// (the other retail kernels checked agree); kernel addresses in the comments are that kernel's.
#include "System.h"
#include "Common.h"
#include "Deci2Manager.h"
#include "ps2_runtime.h"
#include "ps2x/state_io.h"

#include <array>
#include <cctype>
#include <cstdlib>
#include <type_traits>

namespace
{
    constexpr int32_t kLastSocket = 16;    // sockets 1..16
    constexpr int32_t kFirstUserSlot = 2;  // Open allocates from slot 2 (0x8000e93c); slots 1-4 are the kernel's
    constexpr uint32_t kRequestSlots = 32; // the global send-request pool at 0x80024148
    constexpr uint16_t kTtyProtocol = 0x0210;

    struct Slot
    {
        uint16_t protocol = 0; // free when 0
        uint16_t reserved = 0;
        uint32_t opt = 0;
        uint32_t handler = 0;
    };

    struct Request
    {
        int32_t socket = 0; // free when 0
        int32_t dest = 0;
    };

    struct ManagerState
    {
        std::array<Slot, kLastSocket + 1> table{}; // 0x80023c60; entry 0 holds the lock (a copy of the locker's slot)
        std::array<Request, kRequestSlots> requests{};
        uint32_t userArea = 0;  // 0x80023db0, written by every Open before it runs
        uint64_t savedV0 = 0;   // the v0 slot of the kernel's saved context (0xFFFF8020)
        uint32_t event = 0;     // 0x80023c50: the event being delivered; 0 = idle (always, without a transport)
        uint32_t routeHost = 0; // 0x80023c54: set only by a DCMP CONNECT from an IOP-side DECI2 manager
        uint32_t routeIop = 0;  // 0x80023c58
        int32_t readOwner = 0;  // 0x80023c5c: the socket that owns the current READ event
    };
    static_assert(std::is_trivially_copyable_v<ManagerState>, "saved as raw bytes");

    // At kernel boot the manager registers sockets 1-4 for DCMP and three kernel protocols.
    ManagerState bootState()
    {
        ManagerState state;
        state.table[1].protocol = 0x0001; // DCMP
        state.table[2].protocol = 0x0201;
        state.table[3].protocol = 0x021F; // kernel TTY
        state.table[4].protocol = 0x0230;
        return state;
    }

    std::mutex g_deci2Mutex;
    ManagerState g_deci2 = bootState();

    // 0x8000e640: in range and in use.
    bool validSocket(const ManagerState &m, int32_t socket)
    {
        return socket >= 1 && socket <= kLastSocket && m.table[static_cast<size_t>(socket)].protocol != 0;
    }

    // 0x8000e8d8
    int32_t openSocket(ManagerState &m, uint32_t protocolWord, uint32_t opt, uint32_t handler)
    {
        const uint16_t protocol = static_cast<uint16_t>(protocolWord & 0xFFFFu);
        for (int32_t s = 1; s <= kLastSocket; ++s) // duplicate check 0x8000e680 skips free slots
        {
            if (m.table[static_cast<size_t>(s)].protocol != 0 && m.table[static_cast<size_t>(s)].protocol == protocol)
                return -3;
        }
        for (int32_t s = kFirstUserSlot; s <= kLastSocket; ++s)
        {
            Slot &slot = m.table[static_cast<size_t>(s)];
            if (slot.protocol != 0)
                continue;
            // Protocol 0 gets an index back but the slot stays free, as on retail.
            slot.protocol = protocol;
            slot.opt = opt;
            slot.handler = handler;
            return s; // the DCMP notify 0x8000ef48 has no receiver on retail
        }
        return -4;
    }

    // 0x8000e990: only the protocol halfword is cleared; the lock, queued requests and the userarea stay. Slot 1 can be
    // freed but Open never reuses it.
    int32_t closeSocket(ManagerState &m, int32_t socket)
    {
        if (!validSocket(m, socket))
            return -2;
        m.table[static_cast<size_t>(socket)].protocol = 0;
        return 1;
    }

    // What the game's TTY library puts in its write buffer before ReqSend: a DECI2 packet (u16 length) whose text starts
    // after the 12-byte DECI2 + TTYP header. Logged on the host only; the guest sees retail results.
    void observeTtyPacket(const uint8_t *rdram, const Slot &slot)
    {
        static const bool enabled = [] {
            const char *value = std::getenv("PS2X_EE_TTY_LOG");
            return !(value && value[0] == '0');
        }();
        static std::atomic<uint32_t> s_lines{0};
        constexpr uint32_t kMaxLines = 4096;
        if (!enabled || slot.opt == 0)
            return;
        const uint8_t *opt = getConstMemPtr(rdram, slot.opt);
        if (!opt)
            return;
        uint32_t wptr = 0;
        std::memcpy(&wptr, opt + 0x10, sizeof(wptr)); // tinfo.wptr
        const uint8_t *packet = getConstMemPtr(rdram, wptr);
        if (!packet)
            return;
        uint16_t length = 0;
        std::memcpy(&length, packet, sizeof(length));
        if (length <= 0x0C || length > 0x0C + 0x200)
            return;
        std::string text;
        for (uint32_t i = 0x0C; i < length; ++i)
        {
            const uint8_t *byte = getConstMemPtr(rdram, wptr + i);
            if (!byte)
                break;
            const char c = static_cast<char>(*byte);
            if (c == '\r')
                continue;
            text.push_back((c == '\n' || c == '\t' || std::isprint(static_cast<unsigned char>(c))) ? c : '.');
        }
        const uint32_t line = s_lines.fetch_add(1, std::memory_order_relaxed);
        if (line < kMaxLines)
            std::cerr << "[EE TTY] " << text << (text.empty() || text.back() != '\n' ? "\n" : "") << std::flush;
        else if (line == kMaxLines)
            std::cerr << "[EE TTY] further output not logged (PS2X_EE_TTY_LOG=0 turns this log off)" << std::endl;
    }

    // 0x800137a0. Destinations other than 'H'/'I' are queued and return 1 (this game only sends to 'H', which gets -10
    // and queues nothing). On retail the sender 0x80013890 then calls the socket's handler with DECI2_WRITE in user mode
    // and, if the handler's ExSend succeeds, starts the SIF2 transport, which a retail IOP never answers, so the sender
    // stays stuck and later requests pile up until -11 (read from the code, not run). That handler call and transport
    // are not modelled.
    int32_t reqSend(const uint8_t *rdram, ManagerState &m, int32_t socket, uint32_t destWord)
    {
        const int32_t dest = static_cast<int8_t>(destWord & 0xFFu); // lb args[1]
        if (!validSocket(m, socket))
            return -2;
        if (m.table[static_cast<size_t>(socket)].protocol == kTtyProtocol)
            observeTtyPacket(rdram, m.table[static_cast<size_t>(socket)]);
        if ((dest == 'H' && m.routeHost == 0) || (dest == 'I' && m.routeIop == 0))
            return -10; // DECI2_ERR_NOROUTE
        for (Request &request : m.requests)
        {
            if (request.socket != 0)
                continue;
            request.socket = socket;
            request.dest = dest;
            static std::atomic<bool> s_noted{false};
            if (!s_noted.exchange(true))
                std::cerr << "[deci2] ReqSend to destination 0x" << std::hex << (dest & 0xFF) << std::dec
                          << " queued; the DECI2_WRITE handler call and the SIF2 transport that follow on retail aren't"
                             " modelled" << std::endl;
            return 1;
        }
        return -11; // all 32 request slots in use
    }

    // 0x8000f6f0. Without a transport there is never a READ event, so a call past the first checks returns -7.
    int32_t exRecv(const ManagerState &m, int32_t socket, uint32_t buffer)
    {
        if ((buffer & 0xFu) != 0)
            return -5;
        if (!validSocket(m, socket))
            return -2;
        if (m.readOwner != socket || m.event != 1)
            return -7;
        return -7; // unreachable without a READ event (the length checks and the copy follow on retail)
    }

    // 0x80013aa0. Without a transport there is never a WRITE event, so a call past the first checks returns -7.
    int32_t exSend(const ManagerState &m, int32_t socket, uint32_t buffer)
    {
        if (!validSocket(m, socket))
            return -2;
        if ((buffer & 0xFu) != 0)
            return -5;
        return -7; // not inside a WRITE event for this socket (m.event is never 3)
    }

    // 0x8000e9e0: one global lock, held as a copy of the locker's slot in entry 0.
    int32_t exLock(ManagerState &m, int32_t socket)
    {
        if (!validSocket(m, socket))
            return -2;
        if (m.table[0].protocol != 0)
            return -8;
        m.table[0] = m.table[static_cast<size_t>(socket)];
        return 1;
    }

    // 0x8000ea58: no socket validation; ownership is matched by protocol, so an invalid socket gives -9 while a lock is
    // held and 1 while none is (never -2). Out-of-range sockets read kernel memory past the table on retail; they are
    // treated like a free slot (protocol 0), which gives those same results.
    int32_t exUnLock(ManagerState &m, int32_t socket)
    {
        const uint16_t protocol =
            (socket >= 0 && socket <= kLastSocket) ? m.table[static_cast<size_t>(socket)].protocol : uint16_t{0};
        if (protocol != m.table[0].protocol)
            return -9;
        m.table[0].protocol = 0;
        return 1;
    }

    void observeKputs(const uint8_t *rdram, uint32_t text)
    {
        static const bool enabled = [] {
            const char *value = std::getenv("PS2X_EE_TTY_LOG");
            return !(value && value[0] == '0');
        }();
        if (enabled && text != 0)
            std::cerr << "[EE kputs] " << readGuestCStringBounded(rdram, text, 512) << std::endl;
    }
}

namespace ps2x::deci2
{
    CallResult call(const uint8_t *rdram, int32_t code, const uint32_t args[4], uint64_t callerV0)
    {
        std::lock_guard<std::mutex> lock(g_deci2Mutex);
        ManagerState &m = g_deci2;
        // 0x80013fdc: a0 >= 0 saves the caller's context (v0 at 0xFFFF8020) and returns through it; a0 < 0 is negated
        // and returns v0 directly. Both reach the same dispatcher case (0x8000eaa8) with the same side effects.
        const bool savesContext = code >= 0;
        const int32_t function = savesContext ? code : static_cast<int32_t>(0u - static_cast<uint32_t>(code));
        if (savesContext)
            m.savedV0 = callerV0;

        const int32_t socket = static_cast<int32_t>(args[0]);
        int32_t result = -1;
        bool stores = true; // cases that write their result into the saved-v0 slot
        switch (function)
        {
        case 1:
            m.userArea = args[3]; // stored before Open runs, even if it then fails
            result = openSocket(m, args[0], args[1], args[2]);
            break;
        case 2:
            result = closeSocket(m, socket);
            break;
        case 3:
            result = reqSend(rdram, m, socket, args[1]);
            break;
        case 4: // Poll: only SIF2 transport events, which never come; the handler is never called
            if (savesContext)
                return {false, 0};
            return {true, static_cast<int64_t>(m.savedV0)}; // returns whatever is left in the saved-v0 slot
        case 5:
            result = exRecv(m, socket, args[1]);
            stores = false;
            break;
        case 6:
            result = exSend(m, socket, args[1]);
            stores = false;
            break;
        case 7:
            result = reqSend(rdram, m, socket, args[1]);
            stores = false;
            break;
        case 8:
            result = exLock(m, socket);
            stores = false;
            break;
        case 9:
            result = exUnLock(m, socket);
            stores = false;
            break;
        case 16: // kputs: with no route to the host it doesn't read the string; the dispatcher then falls to -1
            observeKputs(rdram, args[0]);
            result = -1;
            break;
        default:
            result = -1;
            break;
        }
        if (stores)
            m.savedV0 = static_cast<uint64_t>(static_cast<int64_t>(result));
        if (savesContext)
        {
            if (!stores)
                return {false, 0}; // codes 5-9 through the saved context: the result is lost
            return {true, static_cast<int64_t>(m.savedV0)};
        }
        return {true, static_cast<int64_t>(result)};
    }

    void save(ps2x::state::Writer &out)
    {
        std::lock_guard<std::mutex> lock(g_deci2Mutex);
        ps2x::state::field(out, g_deci2);
    }

    void load(ps2x::state::Reader &in)
    {
        std::lock_guard<std::mutex> lock(g_deci2Mutex);
        ps2x::state::field(in, g_deci2);
    }
}

namespace ps2_syscalls
{
    void Deci2Call(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)runtime;
        const int32_t code = static_cast<int32_t>(getRegU32(ctx, 4));
        const uint32_t argsAddr = getRegU32(ctx, 5);
        uint32_t args[4] = {};
        if (const uint8_t *ptr = getConstMemPtr(rdram, argsAddr))
            std::memcpy(args, ptr, sizeof(args));
        const ps2x::deci2::CallResult r = ps2x::deci2::call(rdram, code, args, GPR_U64(ctx, 2));
        if (r.changesV0)
            SET_GPR_U64(ctx, 2, r.v0); // v0 only: v1 (the syscall number) is the caller's, as after the kernel's return
    }
}
