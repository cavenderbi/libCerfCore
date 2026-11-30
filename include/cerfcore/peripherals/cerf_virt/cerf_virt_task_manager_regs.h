#pragma once

#if defined(_MSC_VER) && _MSC_VER < 1600
typedef unsigned int   uint32_t;
typedef int            int32_t;
typedef unsigned short uint16_t;
#else
#include <cstdint>
#endif

namespace cerfcore {

namespace CerfVirt {

const uint32_t kTmCmdGen     = 0x00u;
const uint32_t kTmCmdCode    = 0x04u;
const uint32_t kTmCmdPid     = 0x08u;

const uint32_t kTmCmdRunLen  = 0x0Cu;
const uint32_t kTmCmdRunText = 0x100u;

const uint32_t kTmRespCmdGen  = 0x40u;
const uint32_t kTmRespStatus  = 0x44u;
const uint32_t kTmRespErr     = 0x48u;
const uint32_t kTmRespCount   = 0x50u;
const uint32_t kTmRespTotal   = 0x54u;
const uint32_t kTmRecIndex    = 0x60u;
const uint32_t kTmRecKick     = 0x64u;
const uint32_t kTmRespKick    = 0x80u;
const uint32_t kTmGuestReady  = 0x84u;

const uint32_t kTmRecData     = 0x200u;

const uint32_t kTmCmdNone         = 0u;
const uint32_t kTmCmdList         = 1u;
const uint32_t kTmCmdKill         = 2u;
const uint32_t kTmCmdSwitchTo     = 3u;
const uint32_t kTmCmdRun          = 4u;
const uint32_t kTmCmdListWindows  = 5u;
const uint32_t kTmCmdSwitchToWin  = 6u;

const uint32_t kTmRunMaxWchars      = 256u;
const uint32_t kTmMaxProcRecords    = 256u;
const uint32_t kTmProcNameWchars    = 64u;
const uint32_t kTmWindowTitleWchars = 64u;

struct TaskManagerProcRecord {
    uint32_t pid;
    uint32_t parent_pid;
    uint32_t thread_count;
    int32_t  base_priority;
    uint32_t mem_base;
    uint16_t name[kTmProcNameWchars];
};

typedef char TaskManagerProcRecordSize[(sizeof(TaskManagerProcRecord) == 148) ? 1 : -1];

struct TaskManagerWindowRecord {
    uint32_t hwnd;
    uint32_t pid;
    uint32_t thread_id;
    uint32_t flags;
    uint16_t title[kTmWindowTitleWchars];
};

const uint32_t kTmWinFlagVisible = 0x1u;

typedef char TaskManagerWindowRecordSize[(sizeof(TaskManagerWindowRecord) == 144) ? 1 : -1];

}

}
