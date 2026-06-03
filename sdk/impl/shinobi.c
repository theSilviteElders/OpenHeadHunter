#include "shinobi.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// --- kd (Maple) ---
int kdInitSystem(void *work, int size) {
    fprintf(stderr, "[shinobi] kdInitSystem(%p, %d)\n", work, size); return 0; }
void kdExitSystem(void) { fprintf(stderr, "[shinobi] kdExitSystem\n"); }
int kdGetDriverMode(void) { return 0; }
void kdSetDriverMode(int m) { (void)m; }
void kdSetAllStatusRequest(int r) { (void)r; }
int kdDevGetControllerInfo(int p, void *i) { (void)p; memset(i, 0, 64); return 0; }
int kdDevGetFD(int p) { (void)p; return 0; }
int kdDevGetGunInfo(int p, void *i) { (void)p; (void)i; return 0; }
int kdDevGetLCDInfo(int p, void *i) { (void)p; (void)i; return 0; }
int kdDevGetVibrationInfo(int p, void *i) { (void)p; (void)i; return 0; }
void kdExecGun(int p) { (void)p; }
void kdSetBlockRead(int p, void *b, int s) { (void)p; (void)b; (void)s; }
void kdSetBlockWrite(int p, const void *b, int s) { (void)p; (void)b; (void)s; }
void kdSetDeviceKill(int p) { (void)p; }
void kdSetDeviceReset(int p) { (void)p; }
void kdSetFT4Control(int p, int c, int v) { (void)p; (void)c; (void)v; }
void kdSetGetCondition(int p, void *c) { (void)p; (void)c; }
void kdSetGetLastError(int p, int *e) { (void)p; *e = 0; }
void kdSetGetMediaInfo(int p, void *i) { (void)p; (void)i; }
void kdSetResetPattern(int p, int pat) { (void)p; (void)pat; }
void kdSetSetCondition(int p, const void *c) { (void)p; (void)c; }
void kdSetARControl(int p, int c) { (void)p; (void)c; }

// --- mpdrv ---
int  mpdrv_check_port(int p) { (void)p; return 1; }
void mpdrv_dpf(int m) { (void)m; }
void mpdrv_exit(void) {}
void mpdrv_frame_recv_main(void) {}
void mpdrv_frame_recv_pre(void) {}
int  mpdrv_get_gunmode(int p) { (void)p; return 0; }
void mpdrv_hreset(void) {}
void mpdrv_insertnop(void) {}
void mpdrv_set_allstatreq(int r) { (void)r; }
void mpdrv_set_arctrl(int p, int c) { (void)p; (void)c; }
void mpdrv_set_arctrl_ns(int p, int c) { (void)p; (void)c; }
void mpdrv_set_bread(int p, void *b, int s) { (void)p; (void)b; (void)s; }
void mpdrv_set_bread_ns(int p, void *b, int s) { (void)p; (void)b; (void)s; }
void mpdrv_set_bwrite(int p, const void *b, int s) { (void)p; (void)b; (void)s; }
void mpdrv_set_bwrite_ns(int p, const void *b, int s) { (void)p; (void)b; (void)s; }
void mpdrv_set_dkill(int p) { (void)p; }
void mpdrv_set_dreset(int p) { (void)p; }
void mpdrv_set_ft4ctrl(int p, int c, int v) { (void)p; (void)c; (void)v; }
void mpdrv_set_ft4ctrl_ns(int p, int c, int v) { (void)p; (void)c; (void)v; }
void mpdrv_set_getcond(int p, void *c) { (void)p; (void)c; }
void mpdrv_set_getlerr(int p, int *e) { (void)p; (void)e; }
void mpdrv_set_getminfo(int p, void *i) { (void)p; (void)i; }
void mpdrv_set_getminfo_ns(int p, void *i) { (void)p; (void)i; }
void mpdrv_set_setcond_ns(int p, void *c) { (void)p; (void)c; }

// --- pd ---
void pdExitPeripheral(void) {}
void pdGunLeave(int p) { (void)p; }
int  pdLcdGetDirection(int p) { (void)p; return 0; }
int  pdVibGetInfo(int p, void *i) { (void)p; (void)i; return 0; }
int  pdVibIsReady(int p) { (void)p; return 1; }
void pdVibMxSetStopTime(int p, int t) { (void)p; (void)t; }
void pdVibMxStart(int p, int pat) { (void)p; (void)pat; }
void pdVibMxStop(int p) { (void)p; }
void pdVmsLcdBltAsm(int p, const void *s, void *d, int w, int h) { (void)p; (void)s; (void)d; (void)w; (void)h; }
void pdVmsLcdBltAsmFlipH(int p, const void *s, void *d, int w, int h) { (void)p; (void)s; (void)d; (void)w; (void)h; }
void pdVmsLcdBltAsmFlipHV(int p, const void *s, void *d, int w, int h) { (void)p; (void)s; (void)d; (void)w; (void)h; }
void pdVmsLcdBltAsmFlipV(int p, const void *s, void *d, int w, int h) { (void)p; (void)s; (void)d; (void)w; (void)h; }
int  pdVmsLcdIsReady(int p) { (void)p; return 1; }
void pdVmsLcdWrite(int p, const void *d) { (void)p; (void)d; }
void pdVmsLcdWrite1(int p, const void *d) { (void)p; (void)d; }

// --- bu (file I/O) ---
int  buInit(void) { fprintf(stderr, "[shinobi] buInit\n"); return 0; }
int  buMount(const char *dev, const char *fs) { (void)dev; (void)fs; return 1; }
int  buUnmount(const char *dev) { (void)dev; return 1; }
int  buMountDisk(const char *d, const char *f) { (void)d; (void)f; return 1; }
int  buOpenFile(const char *path, int mode) { (void)path; (void)mode; return -1; }
int  buLoadFile(const char *path, void *dst, int max) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    int sz = fread(dst, 1, max, f);
    fclose(f);
    return sz;
}
int  buSaveFile(const char *path, const void *d, int sz) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    int n = fwrite(d, 1, sz, f);
    fclose(f);
    return n;
}
int  buFindFirstFile(const char *p, void *e) { (void)p; (void)e; return -1; }
int  buFindFirstFileEx(const char *p, void *e, int f) { (void)p; (void)e; (void)f; return -1; }
int  buFindNextFile(void *e) { (void)e; return -1; }
int  buFindNextFileEx(void *e, int f) { (void)e; (void)f; return -1; }
int  buFindExecFile(const char *p, void *e) { (void)p; (void)e; return -1; }
int  buGetLastError(void) { return 0; }
int  buGetFileSize(const char *path) { return buLoadFile(path, NULL, 0); }
int  buGetFileInfo(const char *p, void *i) { (void)p; (void)i; return -1; }
int  buGetDiskFree(const char *d) { (void)d; return 0x100000; }
int  buGetDiskInfo(const char *d, void *i) { (void)d; (void)i; return -1; }
int  buIsExistFile(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f); return 1;
}
int  buCalcCRC(const void *d, int len) { (void)d; (void)len; return 0; }
void buSetFileParam(const char *p, int a, int v) { (void)p; (void)a; (void)v; }
void buDisableServer(int on) { (void)on; }
int  buFbrCreateServer(int prio, int stack) { (void)prio; (void)stack; return 0; }
int  buFbrInit(void) { return 0; }

// --- gd (GD-ROM) ---
int gdFsClose(int fd) { (void)fd; return 0; }
int gdFsGetDirInfoG(int fd, void *i) { (void)fd; (void)i; return -1; }
int gdFsGetDrvStatG(void *s) { (void)s; return -1; }
int gdFsGetLE4(const uint8_t *p) { return p[0] | (p[1]<<8) | (p[2]<<16) | (p[3]<<24); }
int gdFsMemcpy(void *d, const void *s, int n) { memcpy(d, s, n); return n; }
int gdFsRead(int fd, void *b, int sect, int cnt) { (void)fd; (void)b; (void)sect; (void)cnt; return -1; }
int gdFsReopenHn(int fd) { (void)fd; return -1; }
int gdFsReqDrvStatG(void *s) { (void)s; return -1; }
int gdFsReqRd32(int lba, int *b, int cnt) { (void)lba; (void)b; (void)cnt; return -1; }
int gdFsSearchName(const char *n, void *e) { (void)n; (void)e; return -1; }
int gdFsSearchPath(const char *p, void *e) { (void)p; (void)e; return -1; }
int gdFsSeek(int fd, int pos, int whence) { (void)fd; (void)pos; (void)whence; return -1; }
int gdFsStopRd(void) { return 0; }
int gdFsWaitCompleteReq(void) { return 0; }

// --- fm (FlashROM) ---
void fmMngExecServer(void) {}
int  fmMngFormat(void) { return 0; }
int  fmMngRead(int b, void *buf) { (void)b; (void)buf; return -1; }
int  fmMngWrite(int b, const void *buf) { (void)b; (void)buf; return -1; }

// --- ov (Overlay) ---
void *ovGetLibTbl(void) { return NULL; }
int   ovLibClose(int l) { (void)l; return 0; }
int   ovLibDeleteTbl(void) { return 0; }
int   ovLibEntryTbl(const void *t) { (void)t; return 0; }
int   ovMdlDeleteTbl(void) { return 0; }
int   ovMdlEntryTbl(const void *t) { (void)t; return 0; }
void *ovSearchLib(int id) { (void)id; return NULL; }
void *ovSearchLibByUuid(const void *u) { (void)u; return NULL; }

// --- vmsfs ---
int  vmsfs_connect(void) { return 0; }
int  vmsfs_init_work_new(void *w, int s) { (void)w; (void)s; return 0; }
int  vmsfs_setwork(void *w) { (void)w; return 0; }
int  vmsfs_setdevicetype(int t) { (void)t; return 0; }
int  vmsfs_ismount(void) { return 0; }
int  vmsfs_isready(void) { return 0; }
int  vmsfs_unmount(void) { return 0; }
void vmsfs_c_execcallback(int r) { (void)r; }
void vmsfs_c_setfname(const char *n) { (void)n; }
void vmsfs_c_setparam(int p) { (void)p; }
int  vmsfs_fgetsize(void *b) { (void)b; return 0; }
int  vmsfs_fread(int b, void *buf) { (void)b; (void)buf; return 0; }
int  vmsfs_fseek(int b, int ofs) { (void)b; (void)ofs; return 0; }
int  vmsfs_memcmp(const void *a, const void *b, int n) { return memcmp(a, b, n); }
int  vmsfs_write_disk_image(const void *d, int s) { (void)d; (void)s; return 0; }
int  vmsio_isready(void) { return 0; }
