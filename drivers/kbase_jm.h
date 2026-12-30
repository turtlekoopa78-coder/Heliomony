// The same clock for Mali GPUs with a job manager (G52, G57, G76, G77, G78), which have no KCPU queues. On trial (Mali-G57, MediaTek).
// Per number: a soft job waits for a soft event, a second one that depends on it is a fence trigger (a real sync file).
// kb_done sets the events. Interface: mali_kbase's JM uapi (GPL-2.0 WITH Linux-syscall-note), as far as it is used.
#pragma once
struct KjAtom { uint64_t jc,udata[2],extres; uint16_t nr_extres; uint8_t jit[2]; struct { uint8_t atom,type; } dep[2]; uint8_t number,prio,device,slot; uint32_t req; uint8_t renderpass,pad[7]; };
struct KjAtomSeq { uint64_t seq_nr; KjAtom a; };                                  // newer drivers
static_assert(sizeof(KjAtom)==56&&sizeof(KjAtomSeq)==64,"atom layout");
// MediaTek's kernel adds a frame number at the end: stride 64 is then the atom without seq_nr, and 72 the one with it
struct KjAtomMtk { KjAtom a; uint64_t frame_nr; }; struct KjAtomMtkSeq { uint64_t seq_nr; KjAtom a; uint64_t frame_nr; };
static_assert(sizeof(KjAtomMtk)==64&&sizeof(KjAtomMtkSeq)==72,"MediaTek atom layout");
struct KjSubmit { uint64_t addr; uint32_t n,stride; }; struct KjEvent { uint32_t code; uint8_t atom; uint64_t udata[2]; };
static_assert(sizeof(KjEvent)==24,"event layout");
struct KjStream { char name[32]; }; struct KjUpdate { uint64_t event; uint32_t status,flags; }; struct KjFence { int fd,stream; };
// atoms: slot i uses numbers 2i+1 (wait) and 2i+2 (trigger)
static void kj_drain(Kbase&k){ KjEvent e; while(read(k.fd,&e,sizeof e)==(ssize_t)sizeof e){ if(!e.atom||e.atom>2*KJ_SLOTS)continue; KjSlot&s=k.slot[(e.atom-1)/2]; s.live&=(uint8_t)~((e.atom&1)?1:2); } }
static void kj_set(Kbase&k,int i){ KjUpdate u={(uint64_t)(uintptr_t)((volatile uint8_t*)k.at+i),1,0}; ioctl(k.fd,_IOW(0x80,28,KjUpdate),&u); }
static bool kj_submit(Kbase&k,KjAtom*a){ KjSubmit s; int r;
  if(k.mtk){ KjAtomMtk m[2]={{a[0],0},{a[1],0}}; s={(uint64_t)(uintptr_t)m,2,sizeof(KjAtomMtk)}; do r=ioctl(k.fd,_IOW(0x80,2,KjSubmit),&s); while(r&&errno==EINTR); return !r; }
  if(!k.wide){ s={(uint64_t)(uintptr_t)a,2,sizeof(KjAtom)}; do r=ioctl(k.fd,_IOW(0x80,2,KjSubmit),&s); while(r&&errno==EINTR); if(!r)return true; if(errno!=EINVAL)return false; k.wide=true; }
  KjAtomSeq w[2]={{0,a[0]},{0,a[1]}}; s={(uint64_t)(uintptr_t)w,2,sizeof(KjAtomSeq)}; do r=ioctl(k.fd,_IOW(0x80,2,KjSubmit),&s); while(r&&errno==EINTR); return !r; }
static int kj_fence(Kbase&k,uint64_t seq){ kj_drain(k); int i=-1;
  for(int n=0;n<KJ_SLOTS;n++){ KjSlot&s=k.slot[n]; if(s.fd>=0&&s.seq==seq)return fcntl(s.fd,F_DUPFD_CLOEXEC,0); if(s.fd>=0&&s.seq<=k.done&&!s.live){ close(s.fd); s.fd=-1; } if(i<0&&s.fd<0&&!s.live)i=n; }
  if(i<0){ errno=EBUSY; return -1; }
  volatile uint8_t*ev=(volatile uint8_t*)k.at+i; *ev=0; KjFence f={-1,k.stream}; KjAtom a[2]; memset(a,0,sizeof a);
  a[0].jc=(uint64_t)(uintptr_t)ev; a[0].number=(uint8_t)(2*i+1); a[0].req=(1u<<9)|5;                                       // soft event wait
  a[1].jc=(uint64_t)(uintptr_t)&f; a[1].number=(uint8_t)(2*i+2); a[1].req=(1u<<9)|2; a[1].dep[0].atom=a[0].number; a[1].dep[0].type=2; // fence trigger, order only
  if(!kj_submit(k,a))return -1; KjSlot&s=k.slot[i]; s.live=3; s.seq=seq; s.fd=f.fd; if(f.fd<0){ kj_set(k,i); return -1; }
  if(seq<=k.done)kj_set(k,i); return fcntl(f.fd,F_DUPFD_CLOEXEC,0); }
static void kj_done(Kbase&k,uint64_t seq){ if(seq>k.done)k.done=seq; for(int i=0;i<KJ_SLOTS;i++){ KjSlot&s=k.slot[i]; if((s.live&1)&&s.seq<=k.done)kj_set(k,i); } kj_drain(k); }
// Is it MediaTek's kernel? Only that one takes an atom of 72 bytes. An atom with nothing to do must come back as it was sent. fd does not block here
static bool kj_probe_mtk(int fd){ KjAtomMtkSeq p; memset(&p,0,sizeof p); p.a.number=255; p.a.udata[0]=0x64726f69646d6f6eull; p.a.udata[1]=~p.a.udata[0];
  KjSubmit s={(uint64_t)(uintptr_t)&p,1,sizeof p}; int r; do r=ioctl(fd,_IOW(0x80,2,KjSubmit),&s); while(r&&errno==EINTR); if(r)return false;
  pollfd w={fd,POLLIN,0}; do r=poll(&w,1,1000); while(r<0&&errno==EINTR); KjEvent e; if(r!=1||read(fd,&e,sizeof e)!=(ssize_t)sizeof e)return false;
  return e.atom==255&&e.udata[0]==p.a.udata[0]&&e.udata[1]==p.a.udata[1]; }
// fd is open and refused the CSF version question
static bool kj_start(Kbase&k,int fd){ auto fail=[&](int s){ int e=errno; k.step=s; close(fd); errno=e; return false; };
  KbVersion v={11,0}; if(ioctl(fd,_IOWR(0x80,0,KbVersion),&v))return fail(12); KbFlags f={0}; if(ioctl(fd,_IOW(0x80,1,KbFlags),&f))return fail(13);
  long page=sysconf(_SC_PAGESIZE); if(mmap(nullptr,(size_t)page,PROT_NONE,MAP_SHARED,fd,3*4096)==MAP_FAILED)return fail(14);
  KbAlloc a; memset(&a,0,sizeof a); a.in.pages=a.in.commit=(uint64_t)page/4096; a.in.flags=0xf|1<<13; if(ioctl(fd,_IOWR(0x80,5,KbAlloc),&a))return fail(15);
  void*p=mmap(nullptr,(size_t)page,PROT_READ|PROT_WRITE,MAP_SHARED,fd,(off_t)a.out.va); if(p==MAP_FAILED)return fail(16);
  KjStream n={"droidmony"}; int st=ioctl(fd,_IOW(0x80,24,KjStream),&n); if(st<0)return fail(17);
  // Arm's driver answers EINVAL to F_SETFL unless O_CLOEXEC is among the flags (its check_flags)
  if(fcntl(fd,F_SETFL,fcntl(fd,F_GETFL)|O_NONBLOCK|O_CLOEXEC)){ int e=errno; close(st); errno=e; return fail(18); }
  k.mtk=kj_probe_mtk(fd);
  k.at=(volatile uint64_t*)p; k.stream=st; k.fd=fd; k.jm=true; return true; }
