#ifndef SST_TCX_SESSION_PRIVILEGE_H
#define SST_TCX_SESSION_PRIVILEGE_H
#include <sys/stat.h>
#include <sys/resource.h>
#include <pwd.h>
#include <grp.h>
#define TCX_LEASE "/var/run/sst-tcx-mode.lock"
#ifndef TCX_CONSOLE_HELPER
#define TCX_CONSOLE_HELPER "/opt/sst/libexec/tcx-console"
#endif
/* Solaris 7 has putenv, but no native unsetenv. Child-only, before exec. */
static void tcx_remove_env(const char *name){
 extern char **environ;char **readp=environ,**writep=environ;size_t n=strlen(name);
 while(*readp){if(strncmp(*readp,name,n)||(*readp)[n]!='=')*writep++=*readp;readp++;}
 *writep=0;
}
static uid_t tcx_uid;
static gid_t tcx_gid;
static int tcx_leased,tcx_console_started,tcx_debug;
static int tcx_trusted(const char *path,int directory) {
 struct stat st;
 if(lstat(path,&st)||st.st_uid!=0||(st.st_mode&022))return 0;
 return directory?S_ISDIR(st.st_mode):S_ISREG(st.st_mode);
}
static int tcx_trusted_path(const char *path) {
 char part[1024];size_t i,n=strlen(path);
 if(path[0]!='/'||n>=sizeof(part))return 0;
 memcpy(part,path,n+1);
 for(i=1;i<n;i++)if(part[i]=='/'){
  part[i]=0;if(!tcx_trusted(part,1))return 0;part[i]='/';
 }
 return tcx_trusted(path,0);
}
static int tcx_console(const char *operation) {
 pid_t pid;int status;
 char *args[]={"sh",TCX_CONSOLE_HELPER,(char *)operation,0};
 char *env[]={"PATH=/usr/sbin:/usr/bin:/sbin", "IFS= \t\n", "LC_ALL=C",0};
 if(!tcx_trusted_path(TCX_CONSOLE_HELPER)||!tcx_trusted_path("/opt/sst/bin/kbd_reset")){fprintf(stderr,"tcx-mode: console helper is missing or writable by other users\n");return -1;}
 pid=fork();if(pid<0)return -1;
 if(pid==0){
  /* No caller environment, descriptors or shell command interpolation. */
  long fd,limit=sysconf(_SC_OPEN_MAX);
  for(fd=3;fd<limit;fd++)close((int)fd);
  if(setgid(0)||setuid(0))_exit(126);
  execve("/bin/sh",args,env);_exit(127);
 }
 while(waitpid(pid,&status,0)<0){if(errno!=EINTR)return -1;}
 return WIFEXITED(status)&&WEXITSTATUS(status)==0?0:-1;
}
static int tcx_session_begin(void) {
 struct stat console,legacy;long fd,limit;const char *debug;
 tcx_uid=getuid();tcx_gid=getgid();
 debug=getenv("SST_TCX_DEBUG");tcx_debug=debug&&!strcmp(debug,"1");
 if(geteuid()!=0){fprintf(stderr,"tcx-mode: reinstall SSTspfb to enable passwordless console modes\n");return -1;}
 /* Only the local console owner may control the physical display. */
 if(stat("/dev/console",&console)||!S_ISCHR(console.st_mode)||
    (tcx_uid!=0&&console.st_uid!=tcx_uid)){
  fprintf(stderr,"tcx-mode: the logged-in console owner is required\n");return -1;
 }
 if(!tcx_trusted("/var",1)||!tcx_trusted("/var/run",1))return -1;
 /* Do not overlap older launchers which still use the legacy lease. */
 if(!lstat("/var/tmp/sst-tcx-mode.lock",&legacy)||errno!=ENOENT){
  fprintf(stderr,"tcx-mode: an older TCX session owns the display\n");return -1;
 }
 umask(077);
 if(mkdir(TCX_LEASE,0700)){
  fprintf(stderr,"tcx-mode: another session owns the display (or stale lease)\n");return -1;
 }
 tcx_leased=1;
 limit=sysconf(_SC_OPEN_MAX);if(limit<0)limit=1024;
 for(fd=0;fd<3;fd++)if(fcntl((int)fd,F_GETFD)<0&&open("/dev/null",O_RDWR)!=(int)fd)return -1;
 for(fd=3;fd<limit;fd++)close((int)fd);
 /* Mark started before running: even partial setup must be undone. */
 tcx_console_started=1;
 if(tcx_console("start"))return -1;
 return 0;
}
static int tcx_drop_application_privileges(void) {
 struct passwd *pw=getpwuid(tcx_uid);
 if(!pw||initgroups(pw->pw_name,tcx_gid)||setgid(tcx_gid)||setuid(tcx_uid))return -1;
 return getuid()==tcx_uid&&geteuid()==tcx_uid&&getgid()==tcx_gid&&getegid()==tcx_gid?0:-1;
}
static int tcx_session_end(void) {
 int bad=0;
 if(tcx_console_started&&tcx_console("stop"))bad=1;
 if(tcx_leased&&rmdir(TCX_LEASE))bad=1;
 return bad?-1:0;
}
#endif
