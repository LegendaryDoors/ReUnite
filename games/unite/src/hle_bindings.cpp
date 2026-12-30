// ReUnite: SDK functions of SLUS-21284 bound to the runtime's HLE handlers by address.
//
// The mechanism is src/sdk_bindings.h's (after urban-reign-recomp's hle_bindings.cpp; CREDITS.md). The list is this
// game's own: each entry names its evidence, and each
// address must be a `verified` row of games/unite/recomp/unite_sdk.csv with the same name (tools/check_hle_bindings.py).
//
// Why these: the runtime models the IOP side of the SIF command/RPC layer as host code (its own sifcmd handler table
// and sifrpc client tables, the IOP heap, loadfile, fileio and libcdvd services), so the EE SDK
// libraries above it are replaced at the SDK boundary, and the kernel syscalls below them (sceSifSetDma, SifSetReg,
// SifGetReg...) run as recompiled code against the runtime's kernel.
//
// Left recompiled on purpose: the SIF syscall stubs (the syscall instruction reaches the kernel by number), sceSifSyncIop
// (GetReg(4) & BOOTEND plus sceResetttyinit, which must run), TTY/DECI2, the alarm and
// thread wrappers and InitAlarm (the kernel patch runs natively), isceSifSendCmd and _sceSifSendCmd (only
// sifrpc's internals call them, and those are bound away), libmpeg/libipu (the game's own decoder drives the emulated
// IPU), the GS/DMA/VIF packet libraries, libpad, libmtap, libmc and newlib.
#include "hle_bindings.h"

namespace reunite::unite
{
    namespace
    {
        constexpr HleBinding kBindings[] = {
            // sifcmd (libkernl). With these bound, the game's _sif_cmd_data 0x4C1418, its handler tables and its SIF0
            // DMAC handler 0x344508 are never used; IOP->EE commands reach the runtime's handler table instead.
            {0x343FB8u, "sceSifInitCmd", "sceSifInitCmd", "waits for the IOP's CMDINIT and records SMCOM; the INIT_CMD handshake is the runtime's"},
            {0x344238u, "sceSifExitCmd", "sceSifExitCmd", "clears the init flag (the SIF0 DMAC handler it would remove was never installed)"},
            {0x343F90u, "sceSifGetSreg", "sceSifGetSreg", "the sregs the IOP's SET_SREG writes live in the runtime's table"},
            {0x344270u, "sceSifSetCmdBuffer", "sceSifSetCmdBuffer", "FMOD's user command table (0x4CF3A0, 16) goes to the runtime's handler table"},
            {0x344288u, "sceSifAddCmdHandler", "sceSifAddCmdHandler", "RPC, fileio, libcdvd, libpad and FMOD handlers go to the runtime's handler table"},
            {0x344300u, "sceSifRemoveCmdHandler", "sceSifRemoveCmdHandler", "the matching removal"},
            {0x344488u, "sceSifSendCmd", "sceSifSendCmd", "FMOD's channel and the system commands; the wrapper, never _sceSifSendCmd 0x344350 (its arguments are shifted)"},
            {0x344650u, "sceSifWriteBackDCache", "sceSifWriteBackDCache", "a cache DHWBIN loop; the runtime has no data cache"},
            // sifrpc (libkernl). The game registers no EE RPC server, only clients.
            {0x33FB00u, "sceSifInitRpc", "sceSifInitRpc", "its INIT_CMD(1) / sreg[0] handshake and RPC handlers are the runtime's"},
            {0x33FCA0u, "sceSifExitRpc", "sceSifExitRpc", "pairs with sceSifInitRpc (called by sceSifRebootIop)"},
            {0x340148u, "sceSifBindRpc", "sceSifBindRpc", "binds to the runtime's IOP services and the loaded IRX servers"},
            {0x340328u, "sceSifCallRpc", "sceSifCallRpc", "calls them; libpad, libmtap, libmc and libsdr stay recompiled above it"},
            {0x340528u, "sceSifCheckStatRpc", "sceSifCheckStatRpc", "the client status those libraries poll"},
            // iopheap (libkernl): the runtime allocates in the virtual IOP's RAM directly.
            {0x341B20u, "sceSifInitIopHeap", "sceSifInitIopHeap", "would bind 0x80000003; the runtime's IOP heap needs no RPC"},
            {0x341BA8u, "sceSifAllocIopHeap", "sceSifAllocIopHeap", "libmpeg's audio buffers and FMOD"},
            {0x341C18u, "sceSifFreeSysMemory", "sceSifFreeSysMemory", "fno 2 on the iopheap client"},
            {0x341C90u, "sceSifFreeIopHeap", "sceSifFreeIopHeap", "the matching free"},
            // loadfile (libkernl): the runtime loads IRX files into the virtual IOP itself.
            {0x3420C0u, "sceSifLoadModule", "sceSifLoadModule", "the module loop 0x3A1328; _sceSifLoadModule 0x341E98 is its only callee"},
            {0x341E50u, "sceSifLoadFileReset", "sceSifLoadFileReset", "resets the loadfile client after the reboot"},
            // iopreset (libkernl). sceSifSyncIop stays recompiled: it is GetReg(4) & BOOTEND plus sceResetttyinit.
            {0x342108u, "sceSifResetIop", "sceSifResetIop", "the RESET_CMD packet becomes the runtime's IOP reboot, with the same SMFLG and register effects"},
            {0x3422B0u, "sceSifRebootIop", "sceSifRebootIop", "the boot's reboot with IOPRP300 (the virtual IOP keeps its own kernel)"},
            // fileio (libkernl): every file the game reads, including the nested DATA.ISO, goes through these;
            // the runtime serves them from the disc image. No fileio server exists on the virtual IOP.
            {0x340C78u, "sceFsInit", "sceFsInit", "would bind 0x80000001 and add the 0x80000011/0x80000013 handlers"},
            {0x340F10u, "sceFsReset", "sceFsReset", "after the reboot (0x3A12C4)"},
            {0x340F48u, "sceOpen", "sceOpen", "fileio open"},
            {0x3411D8u, "sceClose", "sceClose", "fileio close"},
            {0x341350u, "sceLseek", "sceLseek", "fileio lseek"},
            {0x341590u, "sceRead", "sceRead", "fileio read"},
            {0x341800u, "sceWrite", "sceWrite", "fileio write"},
            // libcdvd: the game uses only these three; no cdvdfsv server exists on the virtual IOP.
            {0x3D5888u, "sceCdInit", "sceCdInit", "would bind 0x80000592 and call fno 0"},
            {0x3D5FD8u, "sceCdMmode", "sceCdMmode", "S-command client"},
            {0x3D5D88u, "sceCdDiskReady", "sceCdDiskReady", "0x8000059C, after the module loads"},
        };
    }

    std::span<const HleBinding> hleBindings()
    {
        return kBindings;
    }
}
