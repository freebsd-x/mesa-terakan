/* A stand-in for libdrm's radeon, so that Terakan can be run without a card: an ordinary file is
 * the device, its contents the memory; what is submitted goes nowhere. To see what shaders are
 * compiled to:
 *   cc -shared -fPIC -o nocard.so nocard.c -I/usr/local/include -I/usr/local/include/libdrm
 *   LD_PRELOAD=./nocard.so NOCARD_FILE=/some/new/file R600_NIR_DEBUG=steps ./a-try
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <xf86drm.h>
#include <radeon_drm.h>

static struct { off_t at; __u64 size; } bos[4096];
static unsigned bo_count = 1;
static off_t file_size;

int drmGetDevices2(uint32_t flags, drmDevicePtr devices[], int max)
{
   static drmPciBusInfo bus = {0, 1, 0, 0};
   static drmPciDeviceInfo pci = {.vendor_id = 0x1002, .device_id = 0x6741}; /* HD 6700M (Turks) */
   static char * nodes[DRM_NODE_MAX];
   static drmDevice device;
   (void)flags;
   if (devices == NULL || max < 1) return 1;
   nodes[DRM_NODE_RENDER] = getenv("NOCARD_FILE");
   if (nodes[DRM_NODE_RENDER] == NULL) { fprintf(stderr, "nocard: NOCARD_FILE?\n"); exit(3); }
   int const fd = open(nodes[DRM_NODE_RENDER], O_RDWR | O_CREAT, 0600);
   struct stat st;
   if (fd < 0 || fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) { fprintf(stderr, "nocard: not an ordinary file\n"); exit(3); }
   close(fd);
   device = (drmDevice){.nodes = nodes, .available_nodes = 1 << DRM_NODE_RENDER, .bustype = DRM_BUS_PCI, .businfo.pci = &bus, .deviceinfo.pci = &pci};
   devices[0] = &device;
   return 1;
}
void drmFreeDevices(drmDevicePtr devices[], int count) { (void)devices; (void)count; }

drmVersionPtr drmGetVersion(int fd)
{
   (void)fd;
   drmVersionPtr const v = calloc(1, sizeof(*v));
   v->version_major = 2; v->version_minor = 50;
   v->name = strdup("radeon"); v->name_len = 6;
   return v;
}
void drmFreeVersion(drmVersionPtr v) { if (v) { free(v->name); free(v); } }

int drmCommandWriteRead(int fd, unsigned long command, void * data, unsigned long size)
{
   (void)size;
   switch (command) {
   case DRM_RADEON_GEM_INFO:
      *(struct drm_radeon_gem_info *)data = (struct drm_radeon_gem_info){.gart_size = 512 << 20, .vram_size = 512 << 20, .vram_visible = 256 << 20};
      return 0;
   case DRM_RADEON_INFO: {
      struct drm_radeon_info * const info = data;
      *(__u32 *)(uintptr_t)info->value = info->request == RADEON_INFO_TILING_CONFIG ? 0x0012 : info->request == RADEON_INFO_CLOCK_CRYSTAL_FREQ ? 27000 : 1;
      return 0;
   }
   case DRM_RADEON_GEM_CREATE: {
      struct drm_radeon_gem_create * const c = data;
      if (bo_count >= 4096) return -ENOMEM;
      bos[bo_count].at = file_size;
      bos[bo_count].size = c->size;
      file_size += (off_t)((c->size + 0xffff) & ~(__u64)0xffff);
      if (ftruncate(fd, file_size) != 0) return -errno;
      c->handle = bo_count++;
      return 0;
   }
   case DRM_RADEON_GEM_MMAP: {
      struct drm_radeon_gem_mmap * const m = data;
      m->addr_ptr = (__u64)bos[m->handle].at;
      return 0;
   }
   case DRM_RADEON_CS: {
      /* NOCARD_CS=1: the packets' dwords are printed. */
      struct drm_radeon_cs const * const cs = data;
      __u64 const * const chunks = (__u64 const *)(uintptr_t)cs->chunks;
      if (getenv("NOCARD_CS") == NULL) return 0;
      for (__u32 c = 0; c < cs->num_chunks; ++c) {
         struct drm_radeon_cs_chunk const * const chunk = (void const *)(uintptr_t)chunks[c];
         if (chunk->chunk_id != RADEON_CHUNK_ID_IB) continue;
         __u32 const * const dw = (void const *)(uintptr_t)chunk->chunk_data;
         printf("IB %u:", chunk->length_dw);
         for (__u32 i = 0; i < chunk->length_dw; ++i) printf(" %08x", dw[i]);
         printf("\n");
      }
      return 0;
   }
   default:
      return 0;
   }
}
int drmCommandWrite(int fd, unsigned long command, void * data, unsigned long size) { (void)fd; (void)command; (void)data; (void)size; return 0; }
int drmIoctl(int fd, unsigned long request, void * arg) { (void)fd; (void)request; (void)arg; return 0; }
