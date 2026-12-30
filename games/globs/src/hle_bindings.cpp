// ReUnite: SDK functions of SLUS-21818 bound to the runtime's HLE handlers by address.
//
// The mechanism is src/sdk_bindings.h's; the list is Attack of the Toybots' (games/toybots/src/hle_bindings.cpp, after
// Battle for Volcano Island's and Nicktoons Unite!'s, which say why these and what stays recompiled) at this game's
// addresses. Each function was found from Toybots' verified one (by its instructions, then word by word over its
// length) and checked against the SDK scan's names; the three the scan lacks were placed the same way and named in
// Ghidra. This executable is CodeWarrior's, its Sony libraries GCC's, as
// in the other games. Each address must be a `verified` row of games/globs/recomp/globs_sdk.csv with the same name
// (tools/check_hle_bindings.py).
#include "hle_bindings.h"

namespace reunite::globs
{
    namespace
    {
        constexpr HleBinding kBindings[] = {
            // sifcmd (libkernl). With these bound, the game's own command data, handler tables and SIF0 DMAC handler are
            // never used; IOP->EE commands reach the runtime's handler table instead.
            {0x34A540u, "sceSifInitCmd", "sceSifInitCmd", "waits for the IOP's CMDINIT and records SMCOM; the INIT_CMD handshake is the runtime's"},
            {0x34A7C0u, "sceSifExitCmd", "sceSifExitCmd", "clears the init flag"},
            {0x34A4F8u, "sceSifGetSreg", "sceSifGetSreg", "the sregs the IOP's SET_SREG writes live in the runtime's table"},
            {0x34A7F8u, "sceSifSetCmdBuffer", "sceSifSetCmdBuffer", "FMOD Ex's user command table goes to the runtime's handler table"},
            {0x34A828u, "sceSifAddCmdHandler", "sceSifAddCmdHandler", "RPC, fileio, libcdvd, libpad and FMOD Ex handlers go to the runtime's handler table"},
            {0x34A8A0u, "sceSifRemoveCmdHandler", "sceSifRemoveCmdHandler", "the matching removal"},
            {0x34AA28u, "sceSifSendCmd", "sceSifSendCmd", "FMOD Ex's channels and the system commands"},
            {0x34ABF0u, "sceSifWriteBackDCache", "sceSifWriteBackDCache", "a cache DHWBIN loop; the runtime has no data cache"},
            // sifrpc (libkernl): clients only.
            {0x34ACA0u, "sceSifInitRpc", "sceSifInitRpc", "its INIT_CMD(1) / sreg[0] handshake and RPC handlers are the runtime's"},
            {0x34AE40u, "sceSifExitRpc", "sceSifExitRpc", "pairs with sceSifInitRpc (called by sceSifRebootIop)"},
            {0x34B448u, "sceSifBindRpc", "sceSifBindRpc", "binds to the runtime's IOP services and the loaded IRX servers"},
            {0x34B628u, "sceSifCallRpc", "sceSifCallRpc", "calls them; libpad, libmc and libsdr stay recompiled above it"},
            {0x34B828u, "sceSifCheckStatRpc", "sceSifCheckStatRpc", "the client status those libraries poll"},
            // iopheap (libkernl): the runtime allocates in the virtual IOP's RAM directly.
            {0x34F990u, "sceSifInitIopHeap", "sceSifInitIopHeap", "would bind 0x80000003; the runtime's IOP heap needs no RPC"},
            {0x34FA18u, "sceSifAllocIopHeap", "sceSifAllocIopHeap", "libmpeg's audio buffers and FMOD Ex"},
            {0x34FB08u, "sceSifFreeSysMemory", "sceSifFreeSysMemory", "fno 2 on the iopheap client"},
            {0x34FB80u, "sceSifFreeIopHeap", "sceSifFreeIopHeap", "the matching free"},
            // loadfile (libkernl): the runtime loads IRX files into the virtual IOP itself.
            {0x3508E0u, "sceSifLoadModule", "sceSifLoadModule", "the module loads in the IOP bring-up 0x298410; it calls _sceSifLoadModule 0x3506B8"},
            {0x350070u, "sceSifLoadFileReset", "sceSifLoadFileReset", "resets the loadfile client after the reboot (0x298410)"},
            // iopreset (libkernl). sceSifSyncIop stays recompiled: it is GetReg(4) & BOOTEND plus sceResetttyinit.
            {0x350C40u, "sceSifResetIop", "sceSifResetIop", "the RESET_CMD packet becomes the runtime's IOP reboot, with the same SMFLG and register effects"},
            {0x350E10u, "sceSifRebootIop", "sceSifRebootIop", "the boot's reboot with its IOPRP image (the virtual IOP keeps its own kernel)"},
            // fileio (libkernl): every file the game reads goes through these; the runtime serves them from the disc
            // image. No fileio server exists on the virtual IOP.
            {0x34C568u, "sceFsInit", "sceFsInit", "would bind 0x80000001 and add its handlers"},
            {0x34C800u, "sceFsReset", "sceFsReset", "after the reboot (0x298410)"},
            {0x34CA68u, "sceOpen", "sceOpen", "fileio open"},
            {0x34CCF8u, "sceClose", "sceClose", "fileio close"},
            {0x34CE70u, "sceLseek", "sceLseek", "fileio lseek"},
            {0x34D0B0u, "sceRead", "sceRead", "fileio read"},
            {0x34D320u, "sceWrite", "sceWrite", "fileio write"},
            {0x34F310u, "sceDevctl", "sceDevctl", "devctl(\"cdrom0:\", CDIOC_SPINSTM) in the IOP bring-up 0x298410, as in Volcano and Toybots"},
            // libcdvd: no cdvdfsv server exists on the virtual IOP. sceCdDiskReady_old (0x346AE8) is called only by
            // sceCdDiskReady.
            {0x346800u, "sceCdInit", "sceCdInit", "would bind 0x80000592 and call fno 0"},
            {0x347198u, "sceCdMmode", "sceCdMmode", "S-command client"},
            {0x346D00u, "sceCdDiskReady", "sceCdDiskReady", "0x8000059C, after the module loads"},
        };
    }

    std::span<const HleBinding> hleBindings()
    {
        return kBindings;
    }
}
