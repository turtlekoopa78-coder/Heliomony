// The same clock for Mali GPUs with a job manager (G52, G57, G76, G77, G78), which have no KCPU queues. UNTESTED on hardware.
// MediaTek (Helio, Dimensity) reads a job differently: stride 64 is the job followed by a frame number, not by stock's leading sequence number.
// Sending stock's form there is accepted and read 8 bytes off: no fence comes back, and the next submit waits in the kernel for ever.
// So the form is asked for once, with a job that does nothing (kj_probe). The same question as the driver asks (panvk-kbase-android, jm-v9 022).
// Per number: a soft job waits for a soft event, a second one that depends on it is a fence trigger (a real sync file).
// kb_done sets the events. Interface: mali_kbase's JM uapi (GPL-2.0 WITH Linux-syscall-note), as far as it is used.
#pragma once
struct KjAtom { uint64_t jc,udata[2],extres; uint16_t nr_extres; uint8_t jit[2]; struct { uint8_t atom,type; } dep[2]; uint8_t number,prio,device,slot; uint32_t req; uint8_t renderpass,pad[7]; };
struct KjAtomSeq { uint64_t seq_nr; KjAtom a; };                                  // newer stock drivers
struct KjAtomMtk { KjAtom a; uint32_t frame_nr,pad; };                            // MediaTek
struct KjAtomProbe { uint64_t seq_nr; KjAtom a; uint32_t frame_nr,pad; };         // 72 bytes: MediaTek takes it, stock refuses it
static_assert(sizeof(KjAtom)==56&&sizeof(KjAtomSeq)==64&&sizeof(KjAtomMtk)==64&&sizeof(KjAtomProbe)==72,"atom layout");
enum { KJ_V2=0, KJ_SEQ=1, KJ_MTK=2 };                                             // Kbase::layout
struct KjSubmit { uint64_t addr; uint32_t n,stride; }; struct KjEvent { uint32_t code; uint8_t atom; uint64_t udata[2]; };
struct KjStream { char name[32]; }; struct KjUpdate { uint64_t event; uint32_t status,flags; }; struct KjFence { int fd,stream; };
// atoms: slot i uses numbers 2i+1 (wait) and 2i+2 (trigger)
static void kj_drain(Kbase&k){ KjEvent e; while(read(k.fd,&e,sizeof e)==(ssize_t)sizeof e){ if(!e.atom||e.atom>2*KJ_SLOTS)continue; KjSlot&s=k.slot[(e.atom-1)/2]; s.live&=(uint8_t)~((e.atom&1)?1:2); } }
static void kj_set(Kbase&k,int i){ KjUpdate u={(uint64_t)(uintptr_t)((volatile uint8_t*)k.at+i),1,0}; ioctl(k.fd,_IOW(0x80,28,KjUpdate),&u); }
static bool kj_put(int fd,const void*a,uint32_t n,uint32_t stride){ KjSubmit s={(uint64_t)(uintptr_t)a,n,stride}; int r; do r=ioctl(fd,_IOW(0x80,2,KjSubmit),&s); while(r&&errno==EINTR); return !r; }
// fd has its flags set and nothing submitted yet. The job's number (255) is free again once its event has been read.
static bool kj_probe(Kbase&k,int fd){ KjAtomProbe p; memset(&p,0,sizeof p); p.a.udata[0]=0x6d73682d70726f62ull; p.a.udata[1]=0x652d6a6d2d61746full; p.a.number=255;
  if(!kj_put(fd,&p,1,sizeof p)){ if(errno!=EINVAL)return false; k.layout=KJ_V2; return true; }                                  // stock
  pollfd w={fd,POLLIN,0}; int r; do r=poll(&w,1,1000); while(r<0&&errno==EINTR); if(r!=1){ errno=ETIMEDOUT; return false; }
  KjEvent e; ssize_t got; do got=read(fd,&e,sizeof e); while(got<0&&errno==EINTR);
  if(got!=(ssize_t)sizeof e||e.atom!=255||e.udata[0]!=p.a.udata[0]||e.udata[1]!=p.a.udata[1]){ errno=EPROTO; return false; }     // a form we do not know: better no fences than a hang
  k.layout=KJ_MTK; return true; }
static bool kj_submit(Kbase&k,KjAtom*a){
  if(k.layout==KJ_MTK){ KjAtomMtk m[2]={{a[0],0,0},{a[1],0,0}}; return kj_put(k.fd,m,2,sizeof m[0]); }
  if(k.layout==KJ_V2){ if(kj_put(k.fd,a,2,sizeof(KjAtom)))return true; if(errno!=EINVAL)return false; k.layout=KJ_SEQ; }
  KjAtomSeq w[2]={{0,a[0]},{0,a[1]}}; return kj_put(k.fd,w,2,sizeof w[0]); }
static int kj_fence(Kbase&k,uint64_t seq){ kj_drain(k); int i=-1;
  for(int n=0;n<KJ_SLOTS;n++){ KjSlot&s=k.slot[n]; if(s.fd>=0&&s.seq==seq)return fcntl(s.fd,F_DUPFD_CLOEXEC,0); if(s.fd>=0&&s.seq<=k.done&&!s.live){ close(s.fd); s.fd=-1; } if(i<0&&s.fd<0&&!s.live)i=n; }
  if(i<0){ errno=EBUSY; return -1; }
  volatile uint8_t*ev=(volatile uint8_t*)k.at+i; *ev=0; KjFence f={-1,k.stream}; KjAtom a[2]; memset(a,0,sizeof a);
  a[0].jc=(uint64_t)(uintptr_t)ev; a[0].number=(uint8_t)(2*i+1); a[0].req=(1u<<9)|5;                                       // soft event wait
  a[1].jc=(uint64_t)(uintptr_t)&f; a[1].number=(uint8_t)(2*i+2); a[1].req=(1u<<9)|2; a[1].dep[0].atom=a[0].number; a[1].dep[0].type=2; // fence trigger, order only
  if(!kj_submit(k,a))return -1; KjSlot&s=k.slot[i]; s.live=3; s.seq=seq; s.fd=f.fd; if(f.fd<0){ kj_set(k,i); return -1; }
  if(seq<=k.done)kj_set(k,i); return fcntl(f.fd,F_DUPFD_CLOEXEC,0); }
static void kj_done(Kbase&k,uint64_t seq){ if(seq>k.done)k.done=seq; for(int i=0;i<KJ_SLOTS;i++){ KjSlot&s=k.slot[i]; if((s.live&1)&&s.seq<=k.done)kj_set(k,i); } kj_drain(k); }
// fd is open and refused the CSF version question
static bool kj_start(Kbase&k,int fd){ auto fail=[&](int s){ int e=errno; k.step=s; close(fd); errno=e; return false; };
  KbVersion v={11,0}; if(ioctl(fd,_IOWR(0x80,0,KbVersion),&v))return fail(12); KbFlags f={0}; if(ioctl(fd,_IOW(0x80,1,KbFlags),&f))return fail(13);
  if(!kj_probe(k,fd))return fail(19);
  long page=sysconf(_SC_PAGESIZE); if(mmap(nullptr,(size_t)page,PROT_NONE,MAP_SHARED,fd,3*4096)==MAP_FAILED)return fail(14);
  KbAlloc a; memset(&a,0,sizeof a); a.in.pages=a.in.commit=(uint64_t)page/4096; a.in.flags=0xf|1<<13; if(ioctl(fd,_IOWR(0x80,5,KbAlloc),&a))return fail(15);
  void*p=mmap(nullptr,(size_t)page,PROT_READ|PROT_WRITE,MAP_SHARED,fd,(off_t)a.out.va); if(p==MAP_FAILED)return fail(16);
  KjStream n={"droidmony"}; int st=ioctl(fd,_IOW(0x80,24,KjStream),&n); if(st<0)return fail(17);
  if(fcntl(fd,F_SETFL,fcntl(fd,F_GETFL)|O_NONBLOCK)){ close(st); return fail(18); }
  k.at=(volatile uint64_t*)p; k.stream=st; k.fd=fd; k.jm=true; return true; }
