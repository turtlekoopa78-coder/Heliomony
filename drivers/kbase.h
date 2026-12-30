// A clock of our own for fences on Arm's Mali driver (/dev/mali0, "kbase", GPUs with a command stream frontend: Mali-G310, G610, G710 and later).
// The kernel's own small queues ("KCPU") wait for a number in shared memory and then finish a sync file, which Android and the GPU understand like any other.
// Queued: "wait until the number is at least SEQ", "finish this fence". We raise the number and tell the driver to look. Interface: Linux' uapi of mali_kbase (GPL-2.0 WITH Linux-syscall-note), written down here as far as it is used.
#pragma once
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
enum { KJ_SLOTS=127 }; struct KjSlot { uint64_t seq=0; int fd=-1; uint8_t live=0; };
struct Kbase { bool jm=false,wide=false,mtk=false; int stream=-1; uint64_t done=0; KjSlot slot[KJ_SLOTS]; int fd=-1; volatile uint64_t*at=nullptr; uint8_t queue=0; int step=0; };                // step: how far the start came, for the log
struct KbVersion { uint16_t major,minor; }; struct KbFlags { uint32_t flags; }; union KbAlloc { struct { uint64_t pages,commit,extension,flags; } in; struct { uint64_t flags,va; } out; }; struct KbQueue { uint8_t id,pad[7]; };
struct KbCommand { uint8_t type,pad[7]; uint64_t arg; uint32_t n,flags; }; struct KbEnqueue { uint64_t at; uint32_t n; uint8_t id,pad[3]; }; struct KbWait { uint64_t at,value; uint8_t op,type,pad[6]; }; struct KbFence { int fd,stream; };
#include "kbase_jm.h"
static bool kb_start(Kbase&k){ int fd=open("/dev/mali0",O_RDWR|O_CLOEXEC); if(fd<0){ k.step=1; return false; } auto fail=[&](int s){ int e=errno; k.step=s; close(fd); errno=e; return false; };
  KbVersion v={0,0}; if(ioctl(fd,_IOWR(0x80,52,KbVersion),&v))return kj_start(k,fd); KbFlags f={0}; if(ioctl(fd,_IOW(0x80,1,KbFlags),&f))return fail(3); // 52: the version question of drivers with a command stream; the older ones refuse it
  long page=sysconf(_SC_PAGESIZE); if(mmap(nullptr,(size_t)page,PROT_NONE,MAP_SHARED,fd,3*page)==MAP_FAILED)return fail(4);                          // has to be there before any memory is asked for
  KbAlloc a; memset(&a,0,sizeof a); a.in.pages=a.in.commit=(uint64_t)page/4096; a.in.flags=0xf|1<<13|1<<19; if(ioctl(fd,_IOWR(0x80,5,KbAlloc),&a))return fail(5); // read and written by both sides, the same address on both, for events
  void*p=mmap(nullptr,(size_t)page,PROT_READ|PROT_WRITE,MAP_SHARED,fd,(off_t)a.out.va); if(p==MAP_FAILED)return fail(6);
  KbQueue q; memset(&q,0,sizeof q); if(ioctl(fd,_IOR(0x80,45,KbQueue),&q))return fail(7); k.at=(volatile uint64_t*)p; k.at[0]=k.at[1]=0; k.queue=q.id; k.fd=fd; return true; }
static bool kb_put(Kbase&k,KbCommand&c){ KbEnqueue e; memset(&e,0,sizeof e); e.at=(uint64_t)(uintptr_t)&c; e.n=1; e.id=k.queue; int r; do r=ioctl(k.fd,_IOW(0x80,47,KbEnqueue),&e); while(r&&errno==EINTR); return !r; } // the driver takes one at a time
// a fence that is finished once kb_done was told SEQ or more. The queue works in order, so the numbers must not fall; the caller holds a lock
static int kb_fence(Kbase&k,uint64_t seq){ if(k.jm)return kj_fence(k,seq); KbWait w; memset(&w,0,sizeof w); w.at=(uint64_t)(uintptr_t)k.at; w.value=seq-1; w.op=1; w.type=1; KbCommand c; memset(&c,0,sizeof c); c.type=4; c.arg=(uint64_t)(uintptr_t)&w; c.n=1; if(!kb_put(k,c))return -1; // more than SEQ-1, 64 bits
  KbFence f={-1,-1}; memset(&c,0,sizeof c); c.type=0; c.arg=(uint64_t)(uintptr_t)&f; if(!kb_put(k,c))return -1; return f.fd; }
static void kb_done(Kbase&k,uint64_t seq){ if(k.jm){ kj_done(k,seq); return; } __atomic_store_n((uint64_t*)k.at,seq,__ATOMIC_SEQ_CST); ioctl(k.fd,_IO(0x80,44)); }
