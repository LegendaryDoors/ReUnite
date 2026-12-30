// ReUnite: SDK functions of SLUS-21605 bound to the runtime's HLE handlers by address.
//
// The mechanism is src/sdk_bindings.h's; the list is Battle for Volcano Island's (games/volcano/src/hle_bindings.cpp,
// after Nicktoons Unite!'s, which says why these and what stays recompiled) at this game's addresses. Each function was
// placed from Volcano's verified one and checked against the SDK scan's names.
// Each address must be a `verified` row of games/toybots/recomp/toybots_sdk.csv with the same name
// (tools/check_hle_bindings.py).
#include "hle_bindings.h"

namespace reunite::toybots
{
    namespace
    {
        constexpr HleBinding kBindings[] = {
            // sifcmd (libkernl). With these bound, the game's own command data, handler tables and SIF0 DMAC handler are
            // never used; IOP->EE commands reach the runtime's handler table instead.
            {0x19EF78u, "sceSifInitCmd", "sceSifInitCmd", "waits for the IOP's CMDINIT and records SMCOM; the INIT_CMD handshake is the runtime's"},
            {0x19F1F8u, "sceSifExitCmd", "sceSifExitCmd", "clears the init flag"},
            {0x19EF50u, "sceSifGetSreg", "sceSifGetSreg", "the sregs the IOP's SET_SREG writes live in the runtime's table"},
            {0x19F230u, "sceSifSetCmdBuffer", "sceSifSetCmdBuffer", "FMOD Ex's user command table goes to the runtime's handler table"},
            {0x19F248u, "sceSifAddCmdHandler", "sceSifAddCmdHandler", "RPC, fileio, libcdvd, libpad and FMOD Ex handlers go to the runtime's handler table"},
            {0x19F2C0u, "sceSifRemoveCmdHandler", "sceSifRemoveCmdHandler", "the matching removal"},
            {0x19F448u, "sceSifSendCmd", "sceSifSendCmd", "FMOD Ex's channels and the system commands"},
            {0x19F610u, "sceSifWriteBackDCache", "sceSifWriteBackDCache", "a cache DHWBIN loop; the runtime has no data cache"},
            // sifrpc (libkernl): clients only.
            {0x19A818u, "sceSifInitRpc", "sceSifInitRpc", "its INIT_CMD(1) / sreg[0] handshake and RPC handlers are the runtime's"},
            {0x19A9B8u, "sceSifExitRpc", "sceSifExitRpc", "pairs with sceSifInitRpc (called by sceSifRebootIop)"},
            {0x19AE60u, "sceSifBindRpc", "sceSifBindRpc", "binds to the runtime's IOP services and the loaded IRX servers"},
            {0x19B040u, "sceSifCallRpc", "sceSifCallRpc", "calls them; libpad, libmc and libsdr stay recompiled above it"},
            {0x19B240u, "sceSifCheckStatRpc", "sceSifCheckStatRpc", "the client status those libraries poll"},
            // iopheap (libkernl): the runtime allocates in the virtual IOP's RAM directly.
            {0x19CAE0u, "sceSifInitIopHeap", "sceSifInitIopHeap", "would bind 0x80000003; the runtime's IOP heap needs no RPC"},
            {0x19CB68u, "sceSifAllocIopHeap", "sceSifAllocIopHeap", "libmpeg's audio buffers and FMOD Ex"},
            {0x19CBD8u, "sceSifFreeSysMemory", "sceSifFreeSysMemory", "fno 2 on the iopheap client"},
            {0x19CC50u, "sceSifFreeIopHeap", "sceSifFreeIopHeap", "the matching free"},
            // loadfile (libkernl): the runtime loads IRX files into the virtual IOP itself.
            {0x19D080u, "sceSifLoadModule", "sceSifLoadModule", "the module loads in the IOP bring-up 0x290E10; _sceSifLoadModule 0x19CE58 is its only callee"},
            {0x19CE10u, "sceSifLoadFileReset", "sceSifLoadFileReset", "resets the loadfile client after the reboot (0x290E10)"},
            // iopreset (libkernl). sceSifSyncIop stays recompiled: it is GetReg(4) & BOOTEND plus sceResetttyinit.
            {0x19D0C8u, "sceSifResetIop", "sceSifResetIop", "the RESET_CMD packet becomes the runtime's IOP reboot, with the same SMFLG and register effects"},
            {0x19D270u, "sceSifRebootIop", "sceSifRebootIop", "the boot's reboot with its IOPRP image (the virtual IOP keeps its own kernel)"},
            // fileio (libkernl): every file the game reads goes through these; the runtime serves them from the disc
            // image. No fileio server exists on the virtual IOP.
            {0x19B990u, "sceFsInit", "sceFsInit", "would bind 0x80000001 and add its handlers"},
            {0x19BC28u, "sceFsReset", "sceFsReset", "after the reboot (0x290E10)"},
            {0x19BC60u, "sceOpen", "sceOpen", "fileio open"},
            {0x19BEF0u, "sceClose", "sceClose", "fileio close"},
            {0x19C068u, "sceLseek", "sceLseek", "fileio lseek"},
            {0x19C2A8u, "sceRead", "sceRead", "fileio read"},
            {0x19C518u, "sceWrite", "sceWrite", "fileio write"},
            {0x19C838u, "sceDevctl", "sceDevctl", "devctl(\"cdrom0:\", CDIOC_SPINSTM) in the IOP bring-up 0x290E10, as in Volcano"},
            // libcdvd: no cdvdfsv server exists on the virtual IOP. sceCdDiskReady_old (0x31D120) is called only by
            // sceCdDiskReady.
            {0x31CE38u, "sceCdInit", "sceCdInit", "would bind 0x80000592 and call fno 0"},
            {0x31D800u, "sceCdMmode", "sceCdMmode", "S-command client"},
            {0x31D338u, "sceCdDiskReady", "sceCdDiskReady", "0x8000059C, after the module loads"},
        };
    }

    std::span<const HleBinding> hleBindings()
    {
        return kBindings;
    }
}
