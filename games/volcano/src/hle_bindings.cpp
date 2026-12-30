// ReUnite: SDK functions of SLUS-21469 bound to the runtime's HLE handlers by address.
//
// The mechanism is src/sdk_bindings.h's; the list is Nicktoons Unite!'s (games/unite/src/hle_bindings.cpp, which says why
// these and what stays recompiled) at this game's addresses, plus sceDevctl. Each function was checked against Unite's
// verified one: the same instructions apart from addresses. Each address must be
// a `verified` row of games/volcano/recomp/volcano_sdk.csv with the same name (tools/check_hle_bindings.py).
#include "hle_bindings.h"

namespace reunite::volcano
{
    namespace
    {
        constexpr HleBinding kBindings[] = {
            // sifcmd (libkernl). With these bound, the game's own command data (0x34EC58), handler tables and SIF0 DMAC
            // handler are never used; IOP->EE commands reach the runtime's handler table instead.
            {0x1C05D0u, "sceSifInitCmd", "sceSifInitCmd", "waits for the IOP's CMDINIT and records SMCOM; the INIT_CMD handshake is the runtime's"},
            {0x1C0850u, "sceSifExitCmd", "sceSifExitCmd", "clears the init flag"},
            {0x1C05A8u, "sceSifGetSreg", "sceSifGetSreg", "the sregs the IOP's SET_SREG writes live in the runtime's table"},
            {0x1C0888u, "sceSifSetCmdBuffer", "sceSifSetCmdBuffer", "FMOD's user command table (0x363880, set at 0x2ACCD0) goes to the runtime's handler table"},
            {0x1C08A0u, "sceSifAddCmdHandler", "sceSifAddCmdHandler", "RPC, fileio, libcdvd, libpad and FMOD handlers go to the runtime's handler table"},
            {0x1C0918u, "sceSifRemoveCmdHandler", "sceSifRemoveCmdHandler", "the matching removal"},
            {0x1C0AA0u, "sceSifSendCmd", "sceSifSendCmd", "FMOD's channels and the system commands; the wrapper, never _sceSifSendCmd 0x1C0968"},
            {0x1C0C68u, "sceSifWriteBackDCache", "sceSifWriteBackDCache", "a cache DHWBIN loop; the runtime has no data cache"},
            // sifrpc (libkernl): clients only.
            {0x1C0D18u, "sceSifInitRpc", "sceSifInitRpc", "its INIT_CMD(1) / sreg[0] handshake and RPC handlers are the runtime's"},
            {0x1C0EB8u, "sceSifExitRpc", "sceSifExitRpc", "pairs with sceSifInitRpc (called by sceSifRebootIop)"},
            {0x1C1360u, "sceSifBindRpc", "sceSifBindRpc", "binds to the runtime's IOP services and the loaded IRX servers"},
            {0x1C1540u, "sceSifCallRpc", "sceSifCallRpc", "calls them; libpad, libmc and libsdr stay recompiled above it"},
            {0x1C1740u, "sceSifCheckStatRpc", "sceSifCheckStatRpc", "the client status those libraries poll"},
            // iopheap (libkernl): the runtime allocates in the virtual IOP's RAM directly.
            {0x1C2FE0u, "sceSifInitIopHeap", "sceSifInitIopHeap", "would bind 0x80000003; the runtime's IOP heap needs no RPC"},
            {0x1C3068u, "sceSifAllocIopHeap", "sceSifAllocIopHeap", "libmpeg's audio buffers and FMOD"},
            {0x1C30D8u, "sceSifFreeSysMemory", "sceSifFreeSysMemory", "fno 2 on the iopheap client"},
            {0x1C3150u, "sceSifFreeIopHeap", "sceSifFreeIopHeap", "the matching free"},
            // loadfile (libkernl): the runtime loads IRX files into the virtual IOP itself.
            {0x1C3580u, "sceSifLoadModule", "sceSifLoadModule", "the module loads (0x27B2D0, 0x125D50); _sceSifLoadModule 0x1C3358 is its only callee"},
            {0x1C3310u, "sceSifLoadFileReset", "sceSifLoadFileReset", "resets the loadfile client after the reboot (0x27B060)"},
            // iopreset (libkernl). sceSifSyncIop stays recompiled: it is GetReg(4) & BOOTEND plus sceResetttyinit.
            {0x1C35C8u, "sceSifResetIop", "sceSifResetIop", "the RESET_CMD packet becomes the runtime's IOP reboot, with the same SMFLG and register effects"},
            {0x1C3770u, "sceSifRebootIop", "sceSifRebootIop", "the boot's reboot with its IOPRP image (the virtual IOP keeps its own kernel)"},
            // fileio (libkernl): every file the game reads, including the nested DATA.ISO, goes through these; the
            // runtime serves them from the disc image. No fileio server exists on the virtual IOP.
            {0x1C1E90u, "sceFsInit", "sceFsInit", "would bind 0x80000001 and add its handlers"},
            {0x1C2128u, "sceFsReset", "sceFsReset", "after the reboot (0x27B060)"},
            {0x1C2160u, "sceOpen", "sceOpen", "fileio open"},
            {0x1C23F0u, "sceClose", "sceClose", "fileio close"},
            {0x1C2568u, "sceLseek", "sceLseek", "fileio lseek"},
            {0x1C27A8u, "sceRead", "sceRead", "fileio read"},
            {0x1C2A18u, "sceWrite", "sceWrite", "fileio write"},
            {0x1C2D38u, "sceDevctl", "sceDevctl", "devctl(\"cdrom0:\", CDIOC_SPINSTM) twice in the IOP bring-up 0x27B060, its only calls"},
            // libcdvd: no cdvdfsv server exists on the virtual IOP. sceCdSyncS and sceCdDiskReady_old are called only by
            // these.
            {0x2ADBC0u, "sceCdInit", "sceCdInit", "would bind 0x80000592 and call fno 0"},
            {0x2AE310u, "sceCdMmode", "sceCdMmode", "S-command client"},
            {0x2AE0C0u, "sceCdDiskReady", "sceCdDiskReady", "0x8000059C, after the module loads"},
        };
    }

    std::span<const HleBinding> hleBindings()
    {
        return kBindings;
    }
}
