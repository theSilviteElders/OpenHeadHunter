#ifndef HH_SHINOBI_H
#define HH_SHINOBI_H

#include <stdint.h>

// --- Maple/Peripheral ---
int  kdInitSystem(void *work, int size);
void kdExitSystem(void);
int  kdGetDriverMode(void);
void kdSetDriverMode(int mode);
void kdSetAllStatusRequest(int req);
int  kdDevGetControllerInfo(int port, void *info);
int  kdDevGetFD(int port);
int  kdDevGetGunInfo(int port, void *info);
int  kdDevGetLCDInfo(int port, void *info);
int  kdDevGetVibrationInfo(int port, void *info);
void kdExecGun(int port);
void kdSetBlockRead(int port, void *buf, int size);
void kdSetBlockWrite(int port, const void *buf, int size);
void kdSetDeviceKill(int port);
void kdSetDeviceReset(int port);
void kdSetFT4Control(int port, int cmd, int val);
void kdSetGetCondition(int port, void *cond);
void kdSetGetLastError(int port, int *err);
void kdSetGetMediaInfo(int port, void *info);
void kdSetResetPattern(int port, int pattern);
void kdSetSetCondition(int port, const void *cond);
void kdSetARControl(int port, int ctrl);

// --- Multiport driver ---
int  mpdrv_check_port(int port);
void mpdrv_dpf(int mode);
void mpdrv_exit(void);
void mpdrv_frame_recv_main(void);
void mpdrv_frame_recv_pre(void);
int  mpdrv_get_gunmode(int port);
void mpdrv_hreset(void);
void mpdrv_insertnop(void);
void mpdrv_set_allstatreq(int req);
void mpdrv_set_arctrl(int port, int ctrl);
void mpdrv_set_arctrl_ns(int port, int ctrl);
void mpdrv_set_bread(int port, void *buf, int sz);
void mpdrv_set_bread_ns(int port, void *buf, int sz);
void mpdrv_set_bwrite(int port, const void *buf, int sz);
void mpdrv_set_bwrite_ns(int port, const void *buf, int sz);
void mpdrv_set_dkill(int port);
void mpdrv_set_dreset(int port);
void mpdrv_set_ft4ctrl(int port, int cmd, int val);
void mpdrv_set_ft4ctrl_ns(int port, int cmd, int val);
void mpdrv_set_getcond(int port, void *cond);
void mpdrv_set_getlerr(int port, int *err);
void mpdrv_set_getminfo(int port, void *info);
void mpdrv_set_getminfo_ns(int port, void *info);
void mpdrv_set_setcond_ns(int port, void *cond);

// --- Peripheral ---
void pdExitPeripheral(void);
void pdGunLeave(int port);
int  pdLcdGetDirection(int port);
int  pdVibGetInfo(int port, void *info);
int  pdVibIsReady(int port);
void pdVibMxSetStopTime(int port, int t);
void pdVibMxStart(int port, int pattern);
void pdVibMxStop(int port);
void pdVmsLcdBltAsm(int port, const void *src, void *dst, int w, int h);
void pdVmsLcdBltAsmFlipH(int port, const void *src, void *dst, int w, int h);
void pdVmsLcdBltAsmFlipHV(int port, const void *src, void *dst, int w, int h);
void pdVmsLcdBltAsmFlipV(int port, const void *src, void *dst, int w, int h);
int  pdVmsLcdIsReady(int port);
void pdVmsLcdWrite(int port, const void *data);
void pdVmsLcdWrite1(int port, const void *data);

// --- File I/O ---
int  buInit(void);
int  buMount(const char *dev, const char *fs);
int  buUnmount(const char *dev);
int  buMountDisk(const char *dev, const char *fs);
int  buOpenFile(const char *path, int mode);
int  buLoadFile(const char *path, void *dst, int max_size);
int  buSaveFile(const char *path, const void *data, int size);
int  buFindFirstFile(const char *pat, void *ent);
int  buFindFirstFileEx(const char *pat, void *ent, int flags);
int  buFindNextFile(void *ent);
int  buFindNextFileEx(void *ent, int flags);
int  buFindExecFile(const char *pat, void *ent);
int  buGetLastError(void);
int  buGetFileSize(const char *path);
int  buGetFileInfo(const char *path, void *info);
int  buGetDiskFree(const char *dev);
int  buGetDiskInfo(const char *dev, void *info);
int  buIsExistFile(const char *path);
int  buCalcCRC(const void *data, int len);
void buSetFileParam(const char *path, int attr, int val);
void buDisableServer(int on);
int  buFbrCreateServer(int prio, int stack);
int  buFbrInit(void);

// --- GD-ROM ---
int  gdFsClose(int fd);
int  gdFsGetDirInfoG(int fd, void *info);
int  gdFsGetDrvStatG(void *stat);
int  gdFsGetLE4(const uint8_t *p);
int  gdFsMemcpy(void *dst, const void *src, int n);
int  gdFsRead(int fd, void *buf, int sect, int count);
int  gdFsReopenHn(int fd);
int  gdFsReqDrvStatG(void *stat);
int  gdFsReqRd32(int lba, int *buf, int count);
int  gdFsSearchName(const char *name, void *ent);
int  gdFsSearchPath(const char *path, void *ent);
int  gdFsSeek(int fd, int pos, int whence);
int  gdFsStopRd(void);
int  gdFsWaitCompleteReq(void);

// --- FlashROM ---
void fmMngExecServer(void);
int  fmMngFormat(void);
int  fmMngRead(int blk, void *buf);
int  fmMngWrite(int blk, const void *buf);

// --- Overlay ---
void *ovGetLibTbl(void);
int   ovLibClose(int lib);
int   ovLibDeleteTbl(void);
int   ovLibEntryTbl(const void *tbl);
int   ovMdlDeleteTbl(void);
int   ovMdlEntryTbl(const void *tbl);
void *ovSearchLib(int id);
void *ovSearchLibByUuid(const void *uuid);

// --- VMU filesystem ---
int  vmsfs_connect(void);
int  vmsfs_init_work_new(void *work, int size);
int  vmsfs_setwork(void *work);
int  vmsfs_setdevicetype(int type);
int  vmsfs_ismount(void);
int  vmsfs_isready(void);
int  vmsfs_unmount(void);
void vmsfs_c_execcallback(int result);
void vmsfs_c_setfname(const char *name);
void vmsfs_c_setparam(int param);
int  vmsfs_fgetsize(void *buf);
int  vmsfs_fread(int blk, void *buf);
int  vmsfs_fseek(int blk, int ofs);
int  vmsfs_memcmp(const void *a, const void *b, int n);
int  vmsfs_write_disk_image(const void *data, int size);
int  vmsio_isready(void);
#endif
