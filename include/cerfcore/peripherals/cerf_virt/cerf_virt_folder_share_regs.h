#pragma once

#if defined(_MSC_VER) && _MSC_VER < 1600
typedef unsigned int   uint32_t;
typedef unsigned short uint16_t;
typedef short          int16_t;
typedef unsigned char  uint8_t;
#else
#include <cstdint>
#endif

namespace cerfcore {

namespace CerfVirt {

const uint32_t kFsServerPbAddr = 0x00u;
const uint32_t kFsCode         = 0x04u;
const uint32_t kFsIoPending    = 0x08u;
const uint32_t kFsResult       = 0x0Cu;
const uint32_t kFsEnabled      = 0x10u;
const uint32_t kFsGeneration   = 0x14u;
const uint32_t kFsGuestReady   = 0x18u;
const uint32_t kFsMountPoint   = 0x20u;
const uint32_t kFsMountPointMaxWchars = 64u;

const uint32_t kServerPollCompletion = 0x00u;
const uint32_t kServerGetDriveConfig = 0x04u;
const uint32_t kServerCreate         = 0x05u;
const uint32_t kServerOpen           = 0x06u;
const uint32_t kServerRead           = 0x07u;
const uint32_t kServerWrite          = 0x08u;
const uint32_t kServerSetEOF         = 0x09u;
const uint32_t kServerClose          = 0x0Au;
const uint32_t kServerGetSpace       = 0x0Bu;
const uint32_t kServerMkDir          = 0x0Cu;
const uint32_t kServerRmDir          = 0x0Du;
const uint32_t kServerSetAttributes  = 0x0Eu;
const uint32_t kServerRename         = 0x0Fu;
const uint32_t kServerDelete         = 0x10u;
const uint32_t kServerGetInfo        = 0x11u;
const uint32_t kServerGetFCBInfo     = 0x13u;
const uint32_t kServerGetMaxIOSize   = 0x15u;
const uint32_t kServerFindClose      = 0x16u;

const uint16_t kErrorNoError              = 0;
const uint16_t kErrorFileNotFound         = 0x0002;
const uint16_t kErrorPathNotFound         = 0x0003;
const uint16_t kErrorTooManyOpenFiles     = 0x0004;
const uint16_t kErrorAccessDenied         = 0x0005;
const uint16_t kErrorInvalidHandle        = 0x0006;
const uint16_t kErrorNoMoreFiles          = 0x0012;
const uint16_t kErrorWriteProtect         = 0x0013;
const uint16_t kErrorWriteFault           = 0x001D;
const uint16_t kErrorReadFault            = 0x001E;
const uint16_t kErrorGeneralFailure       = 0x001F;
const uint16_t kErrorSharingViolation     = 0x0020;
const uint16_t kErrorLockViolation        = 0x0021;
const uint16_t kErrorDiskFull             = 0x0027;
const uint16_t kErrorFileExists           = 0x0050;
const uint16_t kErrorInvalidName          = 0x007B;
const uint16_t kErrorAlreadyExists        = 0x00B7;

const uint16_t kOpenAccessReadOnly     = 0x0000;
const uint16_t kOpenAccessWriteOnly    = 0x0001;
const uint16_t kOpenAccessReadWrite    = 0x0002;
const uint16_t kOpenShareDenyReadWrite = 0x0010;
const uint16_t kOpenShareDenyWrite     = 0x0020;
const uint16_t kOpenShareDenyRead      = 0x0030;
const uint16_t kOpenShareDenyNone      = 0x0040;
const uint16_t kOpenShareMask          = 0x0070;

const uint32_t kMaxLfn = 255u;
const uint32_t kFolderShareMaxReadWriteSize = 1024u * 64u;

struct ServerPB {
    uint16_t fStructureSize;
    uint16_t fResult;
    uint32_t fFindTransactionID;
    int16_t  fIndex;
    uint16_t fHandle;
    uint32_t fFileTimeDate;
    uint32_t fSize;
    uint32_t fPosition;
    uint32_t fDTAPtr;
    uint16_t fFileAttributes;
    uint16_t fOpenMode;
    uint8_t  fWildCard;
    struct {
        uint16_t fNameLength;
        uint16_t fName[kMaxLfn + 1];
        uint16_t fName2Length;
        uint16_t fName2[kMaxLfn + 1];
    } fLfn;
    uint32_t fFileCreateTimeDate;
};

typedef char ServerPBSize[(sizeof(ServerPB) == 1068) ? 1 : -1];

}

}
