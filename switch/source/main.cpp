// swmon: background program (sysmodule) the Switch side of NXCockpit.
// Reads the console through Horizon OC and serves it over Wi-Fi. Protocol: PROTOCOL.md
#include "core.hpp"
#include "server.hpp"
#include "store.hpp"

#include <switch.h>

extern "C" {
// Sysmodule settings: no applet, small heap, one fs session.
u32 __nx_applet_type = AppletType_None;
u32 __nx_fs_num_sessions = 1;

#define INNER_HEAP_SIZE 0x180000  // 1.5 MB: socket buffers + HTTP buffers
size_t nx_inner_heap_size = INNER_HEAP_SIZE;
char nx_inner_heap[INNER_HEAP_SIZE];

void __libnx_initheap(void) {
    extern void* fake_heap_start;
    extern void* fake_heap_end;
    fake_heap_start = nx_inner_heap;
    fake_heap_end = nx_inner_heap + nx_inner_heap_size;
}

static void netInit(void) {
    // Socket buffers. The BSD service carves every socket's buffers out of one pool of
    // (tx + rx + udp) * sb_efficiency bytes; 0.1.1 had room for ~2 TCP sockets only, so new
    // connections failed. Now: small buffers, room for ~10 sockets (listen + 4 live + HTTP + UDP).
    SocketInitConfig cfg = *socketGetDefaultInitConfig();
    cfg.tcp_tx_buf_size = 0x2000;
    cfg.tcp_rx_buf_size = 0x1000;
    cfg.tcp_tx_buf_max_size = 0;  // no auto-tuning
    cfg.tcp_rx_buf_max_size = 0;
    cfg.udp_tx_buf_size = 0x800;
    cfg.udp_rx_buf_size = 0x800;
    cfg.sb_efficiency = 8;
    cfg.num_bsd_sessions = 2;
    socketInitialize(&cfg);  // if Wi-Fi is off, sockets still work later when it comes up
}

void __appInit(void) {
    Result rc = smInitialize();
    if (R_FAILED(rc)) diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_InitFail_SM));

    // Tell libnx which firmware it runs on (needed for correct IPC on new firmware).
    if (R_SUCCEEDED(setsysInitialize())) {
        SetSysFirmwareVersion fw;
        if (R_SUCCEEDED(setsysGetFirmwareVersion(&fw))) hosversionSet(MAKEHOSVERSION(fw.major, fw.minor, fw.micro) | BIT(31));
        setsysExit();
    }

    rc = fsInitialize();
    if (R_FAILED(rc)) diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_InitFail_FS));
    fsdevMountSdmc();

    netInit();
}

void __appExit(void) {
    socketExit();
    fsdevUnmountAll();
    fsExit();
    smExit();
}
}

static volatile bool g_running = true;

void platNetReset() {
    socketExit();
    netInit();
}

int main(int argc, char** argv) {
    (void)argc; (void)argv;
    mkdirs("/config/swmon");
    platInit();
    platLog("swmon %s started", SWMON_VERSION);
    serverRun(&g_running);
    platExit();
    return 0;
}
